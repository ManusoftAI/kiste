"""Who speaks when in a long recording, without knowing the people or how many they are.

A small network (pyannote segmentation 3.0, MIT) tells up to three voices apart within ten seconds. Every one of these gets
a voiceprint, and voiceprints that sound alike are the same person. The ready-made way in sherpa-onnx looks at every moment
ten times: about four times slower than this, and in a German conversation of four it found up to 13 people."""
from __future__ import annotations

import hashlib
import io
import os
import tarfile
import urllib.request
from pathlib import Path

import numpy as np

RATE = 16000
MODEL_URL = ("https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-segmentation-models/"
             "sherpa-onnx-pyannote-segmentation-3-0.tar.bz2")
MODEL_SHA256 = "220ad67ca923bef2fa91f2390c786097bf305bceb5e261d4af67b38e938e1079"   # of model.onnx in it
WINDOW, HOP = 10 * RATE, 5 * RATE
FRAME = 270                    # samples per answer of the network
VOICES = np.array([[0, 0, 0], [1, 0, 0], [0, 1, 0], [0, 0, 1], [1, 1, 0], [1, 0, 1], [0, 1, 1]], np.float32)
ENOUGH_S, LITTLE_S = 1.5, 0.4  # speech for a voiceprint that counts; below the second it says nothing
ALIKE = 0.4                    # similarity from which two groups are the same person
PAUSE_S = 0.5                  # a gap this long ends an utterance
BRIEF_S = 3                    # who says less in all is probably a badly heard piece of somebody else


def model(folder: Path) -> Path:
    """Fetched at the first use (6 MB)."""
    path = folder / "speaker/pyannote-segmentation-3.0.onnx"
    if not path.exists():
        with urllib.request.urlopen(MODEL_URL, timeout=60) as r:
            data = r.read()
        with tarfile.open(fileobj=io.BytesIO(data)) as tar:
            data = tar.extractfile("sherpa-onnx-pyannote-segmentation-3-0/model.onnx").read()
        if hashlib.sha256(data).hexdigest() != MODEL_SHA256:
            raise RuntimeError(f"{MODEL_URL} is not the expected file")
        path.parent.mkdir(parents=True, exist_ok=True)
        tmp = path.with_suffix(f".{os.getpid()}.tmp")
        tmp.write_bytes(data)
        tmp.replace(path)
    return path


def runs(on: np.ndarray, pause: int) -> list[tuple[int, int]]:
    """Where `on` is true, [start, end). Gaps shorter than `pause` do not count."""
    edge = np.flatnonzero(np.diff(np.concatenate([[False], on, [False]]).astype(np.int8)))
    out: list[tuple[int, int]] = []
    for a, b in edge.reshape(-1, 2):
        if out and a - out[-1][1] < pause:
            out[-1] = (out[-1][0], int(b))
        else:
            out.append((int(a), int(b)))
    return out


def group(prints: np.ndarray, weight: np.ndarray, apart: np.ndarray, alike: float = ALIKE) -> np.ndarray:
    """Join the two most similar groups until none are alike any more. `apart`: pairs that cannot be the same person,
    because they were told apart within one window. Returns the group of each voiceprint."""
    n = len(prints)
    label, total, apart = np.arange(n), prints * weight[:, None], apart.copy()
    alive = np.ones(n, bool)
    while alive.sum() > 1:
        ids = np.flatnonzero(alive)
        mean = total[ids] / (np.linalg.norm(total[ids], axis=1, keepdims=True) + 1e-9)
        like = mean @ mean.T
        like[apart[np.ix_(ids, ids)]] = -1
        np.fill_diagonal(like, -1)
        a, b = np.unravel_index(like.argmax(), like.shape)
        if like[a, b] < alike:
            break
        a, b = ids[a], ids[b]
        total[a] += total[b]
        apart[a] |= apart[b]
        apart[:, a] |= apart[:, b]
        label[label == b] = a
        alive[b] = False
    return label


def turns(samples: np.ndarray, network, voiceprint, tick=lambda: None) -> tuple[list, dict]:
    """([(start s, end s, speaker)], {speaker: voiceprint}). Speakers count from 0 in the order they first speak.
    network(window) -> [frame, 7], voiceprint(samples) -> unit vector. tick() is called again and again in between."""
    loud = float(np.percentile(np.abs(samples), 99.9)) if len(samples) else 0.0
    if loud < 1e-4:
        return [], {}
    x = np.clip(samples * (0.9 / loud), -1, 1).astype(np.float32)   # the box records very quietly
    parts = []   # (first frame, last frame, window, voice in it, seconds alone, voiceprint)
    for w, at in enumerate(range(0, max(1, len(x) - HOP), HOP)):
        tick()
        piece = x[at:at + WINDOW]
        active = VOICES[network(np.pad(piece, (0, WINDOW - len(piece)))).argmax(1)]
        for v in range(3):
            # Two people one after the other are sometimes one voice for the network: every utterance counts by itself
            for a, b in runs(active[:, v] > 0, int(PAUSE_S * RATE / FRAME)):
                alone = np.repeat((active[a:b, v] > 0) & (active[a:b].sum(1) == 1), FRAME)
                sound = piece[a * FRAME:b * FRAME]
                sound = sound[alone[:len(sound)]]
                if len(sound) >= LITTLE_S * RATE:
                    parts.append((at // FRAME + a, at // FRAME + b, w, v, len(sound) / RATE, voiceprint(sound)))
    if not parts:
        return [], {}
    prints, secs = np.stack([p[5] for p in parts]), np.array([p[4] for p in parts])
    window, voice = np.array([p[2] for p in parts]), np.array([p[3] for p in parts])
    good = np.flatnonzero(secs >= ENOUGH_S)
    if not len(good):
        good = np.array([int(secs.argmax())])
    label = np.full(len(parts), -1)
    apart = (window[good, None] == window[None, good]) & (voice[good, None] != voice[None, good])
    label[good] = group(prints[good], secs[good], apart)

    def centres(ids):
        c = np.stack([(prints[label == i] * secs[label == i, None]).sum(0) for i in ids])
        return c / (np.linalg.norm(c, axis=1, keepdims=True) + 1e-9)
    ids = list(np.unique(label[good]))
    spoken = {i: len(set().union(*(range(p[0], p[1]) for p, k in zip(parts, label) if k == i))) * FRAME / RATE for i in ids}
    big = [i for i in ids if spoken[i] >= BRIEF_S] or [max(ids, key=spoken.get)]
    c = centres(big)
    for k in np.flatnonzero(~np.isin(label, big)):
        label[k] = big[int((c @ prints[k]).argmax())]
    c = centres(big)

    votes = np.zeros((len(x) // FRAME + 1, len(big)), np.float32)
    seen = np.zeros(len(votes), np.float32)
    for w, at in enumerate(range(0, max(1, len(x) - HOP), HOP)):
        first = at // FRAME
        seen[first:first + WINDOW // FRAME] += 1
    for (first, last, *_), who in zip(parts, label):
        votes[first:last, big.index(who)] += 1
    votes /= np.maximum(seen, 1)[:, None]
    who = np.where(votes.max(1) >= 0.5, votes.argmax(1), -1)
    out, start = [], 0
    for i in range(1, len(who) + 1):
        if i == len(who) or who[i] != who[start]:
            if who[start] >= 0:
                out.append((start * FRAME / RATE, i * FRAME / RATE, int(who[start])))
            start = i
    order = list(dict.fromkeys(t[2] for t in out))
    return [(s, e, order.index(k)) for s, e, k in out], {order.index(k): c[k] for k in order}


def network(folder: Path, threads: int = 2):
    import onnxruntime
    options = onnxruntime.SessionOptions()
    options.intra_op_num_threads = threads
    session = onnxruntime.InferenceSession(str(model(folder)), options, providers=["CPUExecutionProvider"])
    name = session.get_inputs()[0].name
    return lambda window: session.run(None, {name: window[None, None]})[0][0]
