"""What was said in a meeting, and by whom: turns the pieces that came from the box into transcript.md and transcript.json.

One meeting after the other, and only while nobody is waiting for an answer. Everything stays on this computer. Voiceprints
of the others are not kept: they are speaker 1, 2 ... of this one meeting."""
from __future__ import annotations

import json
import logging
import tempfile
import time
import wave
from pathlib import Path

import numpy as np

from kiste.apps import Host

from . import speakers
from .store import MAX_TRIES, Store, read, readable, tries, write

log = logging.getLogger("kiste.meetings")

RATE = 16000
NOISE_S = 0.3      # shorter is no word
JOIN_S = 2         # the same person goes on after a pause
LONGEST_S = 60     # then a new paragraph, for the time next to it
MARGIN_S = 0.2     # around what is recognised, otherwise first and last sounds are missing


def paragraphs(turns: list) -> list[list]:
    out: list[list] = []
    for start, end, who in turns:
        if end - start < NOISE_S:
            continue
        if out and out[-1][2] == who and start - out[-1][1] < JOIN_S and end - out[-1][0] <= LONGEST_S:
            out[-1][1] = end
        else:
            out.append([start, end, who])
    return out


class Transcripts:
    def __init__(self, store: Store, host: Host, texts):
        self.store, self.host, self.texts = store, host, texts

    def waiting(self) -> list[Path]:
        return [d for d in self.store.all() if not (d / "transcript.json").exists() and tries(d) < MAX_TRIES]

    def make(self, d: Path) -> dict:
        t0 = time.monotonic()
        (d / "tries").write_text(str(tries(d) + 1))
        samples, broken = self._sound(d)
        turns, prints = speakers.turns(samples, speakers.network(self.host.models), self.host.voiceprint,
                                        self.host.wait_for_quiet)
        names = self._names(prints)
        said = []
        for start, end, who in paragraphs(turns):
            self.host.wait_for_quiet()
            text = self._words(samples[max(0, int((start - MARGIN_S) * RATE)):int((end + MARGIN_S) * RATE)])
            if text:
                said.append({"start": round(start, 1), "end": round(end, 1), "speaker": who, "text": text})
        out = {"started": read(d / "meta.json").get("t") or 0, "seconds": round(len(samples) / RATE), "broken": broken,
               "speakers": names, "unnamed": [k for k, name in enumerate(names) if name != self.host.owner], "said": said}
        write(d / "transcript.md", readable(out))
        write(d / "transcript.json", json.dumps(out, ensure_ascii=False, indent=1))   # last: now it is done
        (d / "tries").unlink(missing_ok=True)
        log.info("meeting %s: %d s, %d speakers, %d paragraphs, took %d s", d.name, out["seconds"], len(names), len(said),
                 time.monotonic() - t0)
        return out

    def _sound(self, d: Path) -> tuple[np.ndarray, list[str]]:
        """All pieces in a row. One that cannot be read becomes silence, so that the times after it stay right."""
        from faster_whisper.audio import decode_audio
        parts, broken = [], []
        for path in sorted(d.glob("[0-9][0-9][0-9].opus")):
            try:
                parts.append(decode_audio(str(path), sampling_rate=RATE))
            except Exception as e:
                log.warning("meeting %s: %s cannot be read: %s", d.name, path.name, e)
                broken.append(path.name)
                parts.append(np.zeros(300 * RATE, np.float32))
        return np.concatenate(parts) if parts else np.zeros(0, np.float32), broken

    def _words(self, samples: np.ndarray) -> str:
        with tempfile.TemporaryDirectory() as tmp:   # every speech recognition takes a file
            path = Path(tmp) / "said.wav"
            with wave.open(str(path), "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(RATE)
                w.writeframes((np.clip(samples, -1, 1) * 32767).astype("<i2").tobytes())
            return self.host.transcribe(path).strip()

    def _names(self, prints: dict) -> list[str]:
        """The owner by the learned voice, everybody else by number. In doubt it is not the owner."""
        names = [self.texts.SPEAKER.format(n=k + 1) for k in range(len(prints))]
        like = [self.host.like_owner(prints[k]) for k in range(len(prints))] if self.host.owner else []
        if like and None not in like:
            log.info("similarity with the owner: %s", ", ".join(f"{x:.2f}" for x in like))
            best = int(np.argmax(like))
            if like[best] >= self.host.owner_min:
                names[best] = self.host.owner
        return names
