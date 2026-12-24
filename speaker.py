"""Speaker recognition: is this the voice of the owner?

Voiceprint with WeSpeaker ResNet34 (ONNX in sherpa-onnx), compared by
cosine similarity with the learned profile (mean of many recordings).

Learn by voice: "Learn my voice", see kiste/lesson.py. Or from the recordings there are:
    uv run python speaker.py enroll            # all data/jobs/*/input.* that were not refused
    uv run python speaker.py test <file>...   # similarity of single files
"""
import hashlib
import json
import os
import sys
import threading
import urllib.request
from pathlib import Path

import numpy as np

from kiste.settings import Settings

_settings = Settings(os.environ)
DATA = _settings.data
MODEL = str(_settings.path("speaker.model", _settings.models / "speaker/wespeaker_en_voxceleb_resnet34_LM.onnx"))
PROFILE = _settings.path("speaker.profile", DATA / "speaker-profile.json")
MIN_SECONDS = 1.0  # shorter recordings: not for the profile, and the value only counts with care (kiste/voices.py)
SCORE_SECONDS = 0.3  # below this the voiceprint says nothing any more
MAX_SECONDS = 30  # enough for a voiceprint. The box waits for the result: 8 minutes of speech took 21 s, it gave up after 10
MODEL_URL = "https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/" + Path(MODEL).name   # sic
MODEL_SHA256 = "ce2c5db3fb2c438f1d58de35577c951bc27ea0d41ef74968de4a480a1a59e39b"

_extractor = None
_loading = threading.Lock()   # the server loads it after the start, and the first question may need it at the same time


def download() -> None:
    """The built-in model (25 MB) at the first use. One of your own has to be there."""
    if Path(MODEL).exists() or _settings.str("speaker.model"):
        return
    with urllib.request.urlopen(MODEL_URL, timeout=60) as r:
        data = r.read()
    if hashlib.sha256(data).hexdigest() != MODEL_SHA256:
        raise RuntimeError(f"{MODEL_URL} is not the expected file")
    Path(MODEL).parent.mkdir(parents=True, exist_ok=True)
    tmp = Path(f"{MODEL}.{os.getpid()}.tmp")   # another program may be fetching it, too
    tmp.write_bytes(data)
    tmp.replace(MODEL)


def extractor():
    global _extractor
    with _loading:
        if _extractor is None:
            download()
            import sherpa_onnx
            cfg = sherpa_onnx.SpeakerEmbeddingExtractorConfig(model=MODEL, num_threads=2)
            _extractor = sherpa_onnx.SpeakerEmbeddingExtractor(cfg)
    return _extractor


def load_audio(path: Path) -> np.ndarray:
    from faster_whisper.audio import decode_audio
    return decode_audio(str(path), sampling_rate=16000)


def trim_silence(samples: np.ndarray, frame: int = 400) -> np.ndarray:
    """Take out quiet pieces, so that pauses do not water down the voice print."""
    n = len(samples) // frame
    if n == 0:
        return samples
    frames = samples[: n * frame].reshape(n, frame)
    rms = np.sqrt((frames ** 2).mean(axis=1))
    keep = rms > max(1e-4, np.percentile(rms, 95) * 0.15)
    return frames[keep].reshape(-1) if keep.any() else samples


def embed(samples: np.ndarray) -> np.ndarray:
    ex = extractor()
    s = ex.create_stream()
    s.accept_waveform(16000, samples.astype(np.float32))
    s.input_finished()
    v = np.array(ex.compute(s), dtype=np.float32)
    return v / (np.linalg.norm(v) + 1e-9)


def embed_file(path: Path, min_seconds: float = MIN_SECONDS):
    """(voiceprint, seconds of speech), or (None, seconds) if too short."""
    samples = load_audio(path)
    peak = float(np.abs(samples).max()) if len(samples) else 0.0
    if peak > 0:  # the box records very quietly (RMS ~0.005), so bring everything to the same level
        samples = samples * (0.9 / peak)
    samples = trim_silence(samples)
    secs = len(samples) / 16000
    if secs < min_seconds:
        return None, secs
    return embed(samples[:MAX_SECONDS * 16000]), secs


def load_profile():
    """One profile per device (box, iphone ...): {source: voiceprint}."""
    if not PROFILE.exists():
        return None
    p = json.loads(PROFILE.read_text())
    return {k: np.array(v, dtype=np.float32) for k, v in p["profiles"].items()}


def score_file(path: Path):
    """(similarity 0..1 or None, seconds). None = cannot be checked (no profile, too short).

    The best value of all device profiles, so that another microphone does no harm."""
    prof = load_profile()
    if not prof:
        return None, 0.0
    v, secs = embed_file(path, SCORE_SECONDS)
    if v is None:
        return None, secs
    return max(float(np.dot(v, c)) for c in prof.values()), secs


def save(profiles: dict, info: dict, check: bool) -> dict:
    """check: switch the voice check on, unless the settings say otherwise."""
    profile = {"model": Path(MODEL).name, "profiles": profiles, "info": info, "check": check}
    PROFILE.parent.mkdir(parents=True, exist_ok=True)
    tmp = PROFILE.with_name(PROFILE.name + ".tmp")   # the server may be reading it right now
    tmp.write_text(json.dumps(profile))
    tmp.replace(PROFILE)
    return profile


def check_wanted() -> bool:
    """Was a voice learned by voice? A file that cannot be read counts as yes: it must not let everybody in."""
    try:
        return bool(json.loads(PROFILE.read_text()).get("check"))
    except FileNotFoundError:
        return False
    except (OSError, ValueError, AttributeError):
        return True


def learn(source: str, prints: list, minimum: float) -> bool:
    """A profile for this device from a few sentences, the other devices keep theirs. False = they do not sound like one
    person: all but one have to be recognised by the others."""
    m = np.stack(prints)
    others = m.sum(axis=0) - m
    alike = (m * others).sum(axis=1) / (np.linalg.norm(others, axis=1) + 1e-9)
    if (alike >= minimum).sum() < len(m) - 1:
        return False
    c, keep = centroid(m)
    try:
        old = json.loads(PROFILE.read_text())
    except (OSError, ValueError):
        old = {}
    if old.get("model") != Path(MODEL).name:   # voiceprints of another model cannot be compared
        old = {}
    save({**old.get("profiles", {}), source: c.tolist()},
         {**old.get("info", {}), source: {"samples": int(keep.sum()), "own_median": round(float(np.median(alike)), 3)}}, True)
    return True


def centroid(m: np.ndarray):
    """Mean without outliers (other voices, music in the background, noise)."""
    keep = np.ones(len(m), bool)
    for _ in range(2):
        c = m[keep].mean(axis=0)
        c /= np.linalg.norm(c)
        sims = m @ c
        keep = sims > max(0.45, np.median(sims[keep]) - 0.2)
    c = m[keep].mean(axis=0)
    return c / np.linalg.norm(c), keep


def own_recordings() -> list[Path]:
    """All recordings but the refused ones: many of them would move the profile towards the other voice."""
    def own(p: Path) -> bool:
        try:
            job = json.loads((p.parent / "job.json").read_text())
            return job.get("who") not in ("kids", "reject", "unclear") and (job.get("speaker") or {}).get("ok") is not False
        except FileNotFoundError:
            return True
        except (OSError, ValueError, AttributeError):
            return False
    return [p for p in sorted((DATA / "jobs").glob("*/input.*")) if own(p)]


def enroll(paths: list[Path]) -> dict:
    groups: dict[str, list] = {}
    for p in paths:
        try:
            job = json.loads((p.parent / "job.json").read_text()) if (p.parent / "job.json").exists() else {}
            src = job.get("source") or "other"
            if src == "test":  # test recordings are synthetic voices
                continue
            v, secs = embed_file(p)
        except Exception as e:
            print(f"  skipped {p}: {e}", file=sys.stderr)
            continue
        if v is not None:
            groups.setdefault(src, []).append((str(p), v))
    profiles, info = {}, {}
    for src, items in groups.items():
        if len(items) < 3:
            continue
        m = np.stack([v for _, v in items])
        c, keep = centroid(m)
        sims = m @ c
        profiles[src] = c.tolist()
        info[src] = {"samples": int(keep.sum()), "own_median": round(float(np.median(sims[keep])), 3),
                     "dropped": [(items[i][0], round(float(sims[i]), 3)) for i in range(len(m)) if not keep[i]]}
    if not profiles:
        raise SystemExit("not enough usable recordings")
    return save(profiles, info, check_wanted())


if __name__ == "__main__":
    cmd = sys.argv[1] if len(sys.argv) > 1 else ""
    if cmd == "enroll":
        files = [Path(a) for a in sys.argv[2:]] or own_recordings()
        p = enroll(files)
        print(json.dumps(p["info"], indent=1, ensure_ascii=False))
        print("Learned. Now set [speaker] check = \"log\" in config/kiste.toml, restart the server and talk to the box for a "
              "while,\nothers too. The log shows a score per recording; min goes between yours and theirs, then check = \"on\".")
    elif cmd == "test":
        for a in sys.argv[2:]:
            print(a, score_file(Path(a)))
    else:
        print(__doc__)
