"""Recordings the box has sent late: says at once that they have arrived, and roughly when the answer will be there."""
from __future__ import annotations

import json
import logging
import math
import uuid
from pathlib import Path
from statistics import median
from typing import Callable

from .jobs import Jobs, is_done, now_iso

log = logging.getLogger("kiste.arrivals")

KEEP = 5            # so many of the last times count
MOST = 100          # recordings, more are not looked at


class Arrivals:
    def __init__(self, jobs: Jobs, voice, lang, file: Path, late: Callable[[dict], bool] = lambda job: True):
        """file: how long the last ones took, compared with model(). late(job): did it wait on the box?"""
        self.jobs, self.voice, self.lang, self.file, self.late = jobs, voice, lang, file, late

    @staticmethod
    def model(recordings: int) -> float:
        """Seconds from the last upload until the answer is known, with an agent on a small PC: 2 took 54 s, 6 took 100, 13 took 202,
        24 took 382. Voicing the rest of it takes up to 100 s more, but by then it is being listened to."""
        return 30 + 15 * recordings

    def _factors(self) -> list[float]:
        try:
            return [min(6.0, max(0.25, float(x))) for x in json.loads(self.file.read_text())][-KEEP:]
        except FileNotFoundError:
            return []
        except (OSError, ValueError, TypeError) as e:
            log.warning("%s unreadable: %s", self.file.name, e)
            return []

    def learn(self, recordings: int, seconds: float) -> None:
        """Another computer or model is faster or slower."""
        factors = [*self._factors(), round(seconds / self.model(recordings), 2)][-KEEP:]
        try:
            tmp = self.file.with_suffix(".tmp")
            tmp.write_text(json.dumps(factors))
            tmp.replace(self.file)
        except OSError as e:
            log.warning("%s not written: %s", self.file.name, e)

    def seconds(self, recordings: int) -> int:
        return round(self.model(recordings) * median([1.0, *self._factors()] if len(self._factors()) < KEEP else self._factors()))

    def tell(self, device: str) -> dict:
        """What the box asks for when it has sent what was waiting. `job` can be played like an answer; it is not one of the
        box (`source`), so nobody takes it for an answer that was missed."""
        n = sum(1 for j in self.jobs.recent("", MOST, device) if j.get("source") == "box" and not is_done(j) and self.late(j))
        if n < 2:
            return {"recordings": n}
        seconds = self.seconds(n)
        text = self.lang.recordings_arrived(n, max(1, math.ceil(seconds / 60 - 0.25)))   # 4:10 is still "about 4 minutes"
        out = {"recordings": n, "seconds": seconds, "text": text}
        log.info("%d recordings have arrived, the answer in about %d s", n, seconds)
        job_id = str(uuid.uuid4())
        try:
            self.jobs.dir(job_id).mkdir(parents=True)
            audio = self.voice.synthesize(text, self.jobs.dir(job_id) / "answer.m4a")
            self.jobs.save({"id": job_id, "status": "done", "created": now_iso(), "source": "notice", "device": device,
                            "answer": text, "audio": audio.name})
        except Exception:   # the box stays awake long enough all the same
            log.exception("could not voice that the recordings have arrived")
            return out
        return {**out, "job": job_id}
