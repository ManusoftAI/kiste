"""Shared by the fake model libraries: what a recording "says" is looked up by the hash of its samples."""
import hashlib
import json
import os
import threading
from pathlib import Path

import numpy as np

CTL = Path(os.environ["FLOW_CTL"])
_lock = threading.Lock()


def note(kind: str, **data) -> None:
    with _lock, (CTL / f"{kind}.jsonl").open("a") as f:
        f.write(json.dumps(data, ensure_ascii=False) + "\n")


def heard(samples) -> str:
    pcm = np.round(np.asarray(samples) * 32768).astype("<i2").tobytes()
    known = CTL / "heard" / hashlib.sha256(pcm).hexdigest()
    return (known if known.exists() or not (CTL / "says").exists() else CTL / "says").read_text()   # "says": whatever comes out of a real microphone, see tests/client


def tone(w, text: str) -> None:
    w.setnchannels(1)
    w.setsampwidth(2)
    w.setframerate(16000)
    t = np.arange(800 + 40 * len(text)) / 16000
    w.writeframes((np.sin(t * 2 * np.pi * 440) * 8000).astype("<i2").tobytes())
