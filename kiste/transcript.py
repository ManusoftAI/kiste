"""What was said in a meeting, and by whom: turns the pieces that came from the box into transcript.md and transcript.json.

One meeting after the other, and only while nobody is waiting for an answer. Everything stays on this computer. Voiceprints
of the others are not kept: they are speaker 1, 2 ... of this one meeting."""
from __future__ import annotations

import json
import logging
import tempfile
import threading
import time
import wave
from datetime import datetime
from pathlib import Path

import numpy as np

from . import speakers

log = logging.getLogger("kiste.transcript")

RATE = 16000
MAX_TRIES = 5      # a restart of the server counts, too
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


def clock(seconds: float) -> str:
    s = int(seconds)
    return f"{s // 3600}:{s // 60 % 60:02}:{s % 60:02}" if s >= 3600 else f"{s // 60}:{s % 60:02}"


class Transcripts:
    def __init__(self, folder: Path, stt, language: str, speaker_name: str, owner: str, owner_min: float, models: Path,
                 busy):
        """busy(): somebody is waiting for an answer. Without a name the owner gets a number like everybody."""
        self.folder, self.stt, self.language, self.models, self.busy = folder, stt, language, models, busy
        self.speaker_name, self.owner, self.owner_min = speaker_name, owner, owner_min
        self._news = threading.Event()

    def start(self) -> None:
        threading.Thread(target=self._work, daemon=True).start()

    def look(self) -> None:
        self._news.set()

    def _work(self) -> None:
        while True:
            for d in self.waiting():
                try:
                    self.make(d)
                except Exception:
                    log.exception("meeting %s: no transcript", d.name)
            self._news.wait(3600)
            self._news.clear()

    def waiting(self) -> list[Path]:
        def tries(d: Path) -> int:
            try:
                return int((d / "tries").read_text())
            except (OSError, ValueError):
                return 0
        return [d for d in sorted(self.folder.glob("*")) if (d / "end.json").exists()
                and not (d / "transcript.json").exists() and tries(d) < MAX_TRIES]

    def _patient(self) -> None:
        while self.busy():
            time.sleep(0.5)

    def make(self, d: Path) -> dict:
        t0, tries = time.monotonic(), d / "tries"
        tries.write_text(str(int(tries.read_text()) + 1 if tries.exists() else 1))
        samples, broken = self._sound(d)
        turns, prints = speakers.turns(samples, speakers.network(self.models), self._voiceprint, self._patient)
        names = self._names(prints)
        said = []
        for start, end, who in paragraphs(turns):
            self._patient()
            text = self._words(samples[max(0, int((start - MARGIN_S) * RATE)):int((end + MARGIN_S) * RATE)])
            if text:
                said.append({"start": round(start, 1), "end": round(end, 1), "speaker": who, "text": text})
        try:
            began = json.loads((d / "meta.json").read_text()).get("t") or 0
        except (OSError, ValueError):
            began = 0
        out = {"started": began, "seconds": round(len(samples) / RATE), "broken": broken, "speakers": names, "said": said}
        self._write(d / "transcript.md", self.readable(out))
        self._write(d / "transcript.json", json.dumps(out, ensure_ascii=False, indent=1))   # last: now it is done
        tries.unlink(missing_ok=True)
        log.info("meeting %s: %d s, %d speakers, %d paragraphs, took %d s", d.name, out["seconds"], len(names), len(said),
                 time.monotonic() - t0)
        return out

    def readable(self, t: dict) -> str:
        when = f" {datetime.fromtimestamp(t['started']):%Y-%m-%d %H:%M}" if t["started"] else ""
        lines = [f"# Meeting{when}", "", f"{clock(t['seconds'])} · {', '.join(t['speakers']) or '–'}"]
        for s in t["said"]:
            lines += ["", f"**{t['speakers'][s['speaker']]}** ({clock(s['start'])})  ", s["text"]]
        return "\n".join(lines) + "\n"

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
            return self.stt.transcribe(path, self.language).strip()

    @staticmethod
    def _voiceprint(samples: np.ndarray) -> np.ndarray:
        import speaker
        return speaker.embed(samples)

    def _names(self, prints: dict) -> list[str]:
        """The owner by the learned voice, everybody else by number. In doubt it is not the owner."""
        import speaker
        names = [self.speaker_name.format(n=k + 1) for k in range(len(prints))]
        try:
            learned = speaker.load_profile() or {}
        except (OSError, ValueError, KeyError, AttributeError):
            learned = {}
        if prints and learned and self.owner:
            like = [max(float(np.dot(prints[k], c)) for c in learned.values()) for k in range(len(prints))]
            best = int(np.argmax(like))
            log.info("similarity with the owner: %s", ", ".join(f"{x:.2f}" for x in like))
            if like[best] >= self.owner_min:
                names[best] = self.owner
        return names

    @staticmethod
    def _write(path: Path, text: str) -> None:
        tmp = path.with_name(f".{path.name}.tmp")
        tmp.write_text(text, encoding="utf-8")
        tmp.replace(path)
