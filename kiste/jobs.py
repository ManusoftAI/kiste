"""Jobs on disk: data/jobs/<id>/job.json plus recording and answer, so nothing is lost when box or server restart."""
from __future__ import annotations

import json
import logging
import threading
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Callable, Optional

log = logging.getLogger("kiste.jobs")

DONE_STATES = {"done", "error"}


def now_iso() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def utc(time_text: str) -> str:
    """Any ISO time written like now_iso() does, to compare the two as text. In an address a + arrives as a space."""
    try:
        t = datetime.fromisoformat(time_text.replace(" ", "+") if "T" in time_text else time_text)
    except ValueError:
        return time_text
    return (t if t.tzinfo else t.replace(tzinfo=timezone.utc)).astimezone(timezone.utc).isoformat(timespec="seconds")


def is_done(job: dict) -> bool:
    return job.get("status") in DONE_STATES


def is_readable(job: dict) -> bool:
    """The whole answer is known, and there is enough of its voice to begin: the rest is made faster than it is listened to.
    Two parts, because the first may only be "I am looking it up", said long before."""
    return is_done(job) or (job.get("status") == "speaking" and len(job.get("parts") or []) >= 2)


class Jobs:
    def __init__(self, folder: Path):
        self.folder = folder
        self._changed = threading.Condition()
        self._index: Optional[dict[str, tuple[str, str, str]]] = None   # id -> (created, updated, device), see recent()

    def dir(self, job_id: str) -> Path:
        return self.folder / job_id

    def load(self, job_id: str) -> Optional[dict]:
        try:
            job = json.loads((self.dir(job_id) / "job.json").read_text())
        except FileNotFoundError:
            return None
        except (OSError, ValueError) as e:   # e.g. empty after a power cut: must not break the start or the list
            log.error("job %s: job.json unreadable: %s", job_id, e)
            return None
        return job if isinstance(job, dict) else None

    def _write(self, job: dict) -> None:
        d = self.dir(job["id"])
        d.mkdir(parents=True, exist_ok=True)
        tmp = d / "job.json.tmp"
        tmp.write_text(json.dumps(job, ensure_ascii=False, indent=1))
        tmp.replace(d / "job.json")
        if self._index is not None:
            self._index[job["id"]] = self._times(job)

    @staticmethod
    def _times(job: dict) -> tuple[str, str, str]:
        created = job.get("created", "")
        return created, job.get("updated", created), job.get("device", "")

    def save(self, job: dict) -> None:
        with self._changed:
            self._write(job)

    def update(self, job_id: str, **fields) -> dict:
        with self._changed:
            job = self.load(job_id) or {"id": job_id}
            job.update(fields)
            job["updated"] = now_iso()
            self._write(job)
            self._changed.notify_all()
            return job

    def all(self) -> list[dict]:
        """Oldest first."""
        found = [self.load(d.name) for d in self.folder.iterdir()] if self.folder.exists() else []
        return sorted((j for j in found if j), key=lambda j: j.get("created", ""))

    def recent(self, since: str, limit: int, device: str = "") -> list[dict]:
        """The newest `limit` jobs changed after `since`, oldest first; with `device` not those of other devices. The box
        asks every minute, for years: only these are read from disk, not all there have ever been."""
        since = utc(since)
        with self._changed:
            if self._index is None:
                self._index = {j["id"]: self._times(j) for j in self.all() if "id" in j}
            found: list[dict] = []
            for job_id, (_, updated, asked_by) in reversed(sorted(self._index.items(), key=lambda e: e[1][0])):
                if len(found) == limit:
                    break
                if updated > since and (not device or asked_by in ("", device)):
                    if job := self.load(job_id):
                        found.append(job)
                    else:   # cleaned up
                        del self._index[job_id]
            return found[::-1]

    def wait(self, job_id: str, seconds: float, until: Optional[Callable[[dict], bool]] = None) -> Optional[dict]:
        """Wait until the job is finished (or `until(job)` is true), at most `seconds` (capped at 55)."""
        deadline = time.monotonic() + max(0.0, min(seconds, 55.0))
        with self._changed:
            while True:
                job = self.load(job_id)
                if job is None or is_done(job) or (until and until(job)):
                    return job
                left = deadline - time.monotonic()
                if left <= 0:
                    return job
                self._changed.wait(left)

    def drop_recording(self, job_id: str) -> None:
        for f in self.dir(job_id).glob("input.*"):
            f.unlink(missing_ok=True)
