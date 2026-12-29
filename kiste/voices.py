"""Who is speaking? Sorts every recording as soon as it is uploaded, so that the box knows it at once and never reads
the owner's waiting answers to someone else. In doubt it is never the owner.

owner    recognised, or text (which needs the token)
short    too short to check, but in the middle of the owner's conversation; the brain is told so
kids     another voice, goes to the kids profile
reject   another voice, and there is no kids profile
unclear  cannot be checked (too short, check failed)
"""
from __future__ import annotations

import json
import logging
import threading
import time
from pathlib import Path

log = logging.getLogger("kiste.voices")

FOREIGN = ("kids", "reject", "unclear")   # these jobs are not part of the owner's conversation
# Below 1 s of speech the similarity scatters more. Measured on 2026-12-22: other voices <= 0.22 at any length, the owner
# from 0.5 s on above 0.25 in 93-99 %. In between, as for very short ones, it counts who was recognised last.
SURELY_FOREIGN = 0.25
SHORT_SECS = 0.5   # below this nobody is told apart any more


class VoiceCheck:
    def __init__(self, jobs, file: Path, mode: str, owner_min: float, short_reply_min: float, owner_memory,
                 kids_ready, kids_idle_min: float):
        self.jobs, self.file, self.mode = jobs, file, mode
        self.owner_min, self.short_reply_min = owner_min, short_reply_min
        self.owner_memory, self.kids_ready, self.kids_idle_min = owner_memory, kids_ready, kids_idle_min
        self.talked_at = 0.0   # the owner got an answer in a conversation that is not in owner_memory
        self.lesson = None   # kiste/lesson.py, set by the server
        self._lock = threading.Lock()

    @property
    def active(self) -> bool:
        return self.mode in ("log", "on")

    def _last(self) -> dict:
        """When the owner and when another voice was last recognised for sure."""
        try:
            return json.loads(self.file.read_text())
        except (OSError, ValueError):
            return {}

    def _remember(self, kind: str) -> None:
        tmp = self.file.with_suffix(".tmp")
        tmp.write_text(json.dumps({**self._last(), kind: time.time()}))
        tmp.replace(self.file)

    def classify(self, job_id: str) -> str:
        with self._lock:
            job = self.jobs.load(job_id) or {}
            if job.get("who"):
                return job["who"]
            if job.get("kids"):   # asked at their own screen: whoever it is, nobody gets more there than a child
                return self.jobs.update(job_id, who="kids")["who"]
            if job.get("input") and self.lesson and self.lesson.running(job.get("source") or ""):
                self.jobs.update(job_id, lesson=True)   # never a question for the brain, whoever is speaking
                if self.lesson.unchecked:
                    return self.jobs.update(job_id, who="owner")["who"]
            if not job.get("input") or not self.active:
                return self.jobs.update(job_id, who="owner")["who"]
            t = time.monotonic()
            score, secs, short, not_learned, failed = self._measure(self.jobs.dir(job_id) / job["input"], job_id)
            who = self._decide(score, secs, short, bool(job.get("new")))
            if self.mode == "log":
                log.info("job %s would be %s (only measuring)", job_id, who)
                who = "owner"
            shown = None if score is None else round(score, 3)
            log.info("job %s speaker score=%s secs=%.1f who=%s mode=%s", job_id, shown, secs, who, self.mode)
            self.jobs.update(job_id, who=who, timings={"speaker": round(time.monotonic() - t, 2)},
                             speaker={"score": shown, "seconds": round(secs, 1), "ok": who in ("owner", "short"),
                                      "short": who == "short", "failed": failed,
                                      **({"not_learned": True} if not_learned else {})})
            return who

    @staticmethod
    def _measure(recording: Path, what: str) -> tuple[float | None, float, bool, bool, bool]:
        """How much it sounds like the owner, seconds of speech, too short, no voice learned yet, failed."""
        try:
            import speaker
            score, secs = speaker.score_file(recording)
            return score, secs, 0 < secs < speaker.MIN_SECONDS, score is None and not speaker.PROFILE.exists(), False
        except Exception:
            log.exception("job %s: voice check failed", what)
            return None, 0.0, False, False, True

    def is_owner(self, recording: Path) -> bool:
        """For a text that is to be written into a computer at once. Without a voice check everybody is the owner, as with questions."""
        if not self.active:
            return True
        with self._lock:
            score, secs, short, _, _ = self._measure(recording, "dictation")
            who = self._decide(score, secs, short, False)
            log.info("dictation speaker score=%s secs=%.1f who=%s mode=%s", None if score is None else round(score, 3), secs, who, self.mode)
            return self.mode == "log" or who in ("owner", "short")

    def switch_on(self) -> None:
        """A voice has just been learned: the one who is speaking."""
        with self._lock:
            self.mode = "on"
            self._remember("owner")

    def _decide(self, score, secs: float, short: bool, new: bool) -> str:
        last, now = self._last(), time.time()
        owner_at, foreign_at = last.get("owner", 0), last.get("foreign", 0)
        owner_fresh = now - max(owner_at, self.owner_memory.last_used, self.talked_at) < self.short_reply_min * 60
        kids = "kids" if self.kids_ready() else "reject"
        if score is not None and (not short or (secs >= SHORT_SECS and not SURELY_FOREIGN <= score < self.owner_min)):
            owner = score >= self.owner_min
            self._remember("owner" if owner else "foreign")
            return "owner" if owner else kids
        if score is not None and score < SURELY_FOREIGN and owner_at > foreign_at:
            return "unclear"   # one word that does not sound like the owner: better ask, this is their conversation
        # Short answers ("yes", "no", "okay") often cannot be checked: let them pass in the middle of a conversation, but
        # tell the brain. It counts who was recognised last: after another voice it is never the owner's.
        if short and not new and owner_at > foreign_at and owner_fresh:
            return "short"
        if short and foreign_at > owner_at and now - foreign_at < self.kids_idle_min * 60 and kids == "kids":
            return "kids"
        return "unclear"

    def classify_upload(self, job_id: str) -> None:
        """While uploading; if it fails, the pipeline tries again."""
        try:
            self.classify(job_id)
        except Exception:
            log.exception("job %s: voice check during the upload failed", job_id)
