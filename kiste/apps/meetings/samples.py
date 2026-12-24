"""What somebody sounded like in a meeting: short pieces of the recording, to find out who it was."""
from __future__ import annotations

import wave
from pathlib import Path

import numpy as np

from .store import read

RATE = 24000        # like the recording
PIECE_S = 300       # one that cannot be read counts as long as this, see transcript.py
LONG_S = 8          # enough to recognise a voice
SHORT_S = 1.5       # less says nothing
MOST = 5            # examples of each
LOUD = 0.16         # -16 dBFS, about as loud as the voice that reads the answers
MAX_GAIN = 200      # people at the other end of the table are very quiet


def times(t: dict, speaker: int) -> list[tuple[float, float]]:
    """Where `speaker` (from 0) can be heard, the best examples first: the long ones, and of those the early ones."""
    said = [(s["start"], min(s["end"], s["start"] + LONG_S)) for s in t.get("said") or [] if s["speaker"] == speaker]
    return sorted((x for x in said if x[1] - x[0] >= SHORT_S), key=lambda x: (round(x[0] - x[1]), x[0]))[:MOST]


def there(d: Path) -> bool:
    return any(d.glob("[0-9][0-9][0-9].opus"))


def cut(d: Path, start: float, end: float) -> np.ndarray:
    """This part of the recording. Only the pieces it lies in are decoded: a meeting may last for hours."""
    import av
    from faster_whisper.audio import decode_audio
    out, at = [], 0.0
    for path in sorted(d.glob("[0-9][0-9][0-9].opus")):
        try:
            with av.open(str(path)) as f:
                length = f.duration / av.time_base
        except Exception:
            length = PIECE_S
        else:
            if at + length > start:
                sound = decode_audio(str(path), sampling_rate=RATE)
                out.append(sound[max(0, int((start - at) * RATE)):int((end - at) * RATE)])
        at += length
        if at >= end:
            break
    return np.concatenate(out) if out else np.zeros(0, np.float32)


def louder(sound: np.ndarray) -> np.ndarray:
    """As loud as the voice of the box. Single bangs are pressed down instead of keeping all the rest quiet."""
    frame = RATE // 50
    if len(sound) < frame:
        return sound
    frames = np.sort(np.sqrt((sound[:len(sound) // frame * frame].reshape(-1, frame).astype(np.float64) ** 2).mean(axis=1)))
    loud = frames[int(len(frames) * 0.9)]   # while speaking: neither the pauses nor a bang
    return np.tanh(sound * min(MAX_GAIN, LOUD / max(loud, 1e-9)))


def save(d: Path, speaker: int, example: int, path: Path) -> bool:
    """Example number `example` (from 1) of `speaker` as a WAV file. False = there is none."""
    found = times(read(d / "transcript.json"), speaker)
    if not 1 <= example <= len(found):
        return False
    sound = louder(cut(d, *found[example - 1]))
    if len(sound) < SHORT_S * RATE / 2:
        return False
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(RATE)
        w.writeframes((sound * 32767).astype("<i2").tobytes())
    return True
