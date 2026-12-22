"""A profile is who is being talked to: a brain with instructions, a memory, and rules. There are two, the owner and
the kids mode for every other voice. Both take the same way through pipeline.py."""
from __future__ import annotations

import json
import logging
import shutil
import threading
import time
from dataclasses import dataclass
from datetime import datetime, timedelta
from pathlib import Path
from typing import Optional

from .contracts import Brain

log = logging.getLogger("kiste.profiles")


@dataclass
class Profile:
    name: str
    brain: Brain
    instructions: str
    called: str                          # what the brain calls this person in notes
    memory: object                       # SessionMemory or HistoryMemory
    failed: str                          # what is said when something goes wrong
    not_understood: str
    foreign: bool = False                # not the owner: recordings are deleted, errors stay vague, questions are logged
    diary: Optional["Diary"] = None
    enabled: bool = True

    def could_run(self) -> bool:
        ready = getattr(self.brain, "ready", None)
        return ready is None or ready()

    def brain_ready(self) -> bool:
        return self.enabled and self.could_run()


class KidsSwitch:
    """"Kids mode on" by voice. It counts until somebody changes [kids] enabled: the latest decision wins."""

    def __init__(self, file: Path, setting: bool):
        self.file, self.setting = file, setting

    def on(self) -> bool:
        try:
            said = json.loads(self.file.read_text())
            return bool(said["on"]) if said["setting"] == self.setting else self.setting
        except (OSError, ValueError, KeyError, TypeError):
            return self.setting

    def turn(self, on: bool) -> None:
        tmp = self.file.with_suffix(".tmp")
        tmp.write_text(json.dumps({"on": on, "setting": self.setting}))
        tmp.replace(self.file)


class Diary:
    """Questions and answers of the kids mode as text for the parents: data/kids/<day>.jsonl. Counts the daily limit."""

    def __init__(self, folder: Path, limit: int, keep_days: int):
        self.folder, self.limit, self.keep_days = folder, limit, keep_days
        self._lock = threading.Lock()

    def _today(self) -> Path:
        return self.folder / f"{datetime.now():%Y-%m-%d}.jsonl"

    def limit_reached(self) -> bool:
        if self.limit <= 0:
            return False
        try:
            return sum(1 for line in self._today().read_text().splitlines() if line.strip()) >= self.limit
        except FileNotFoundError:
            return False

    def question(self, question: str) -> tuple[Path, int]:
        """Written before the answer: failed questions count and are visible, too."""
        with self._lock:
            self.folder.mkdir(parents=True, exist_ok=True)
            f = self._today()
            n = len(f.read_text().splitlines()) if f.exists() else 0
            with f.open("a") as out:
                out.write(json.dumps({"time": f"{datetime.now():%H:%M}", "question": question, "answer": None},
                                     ensure_ascii=False) + "\n")
            return f, n

    def answer(self, entry: tuple[Path, int], answer: str) -> None:
        f, n = entry
        with self._lock:
            lines = f.read_text().splitlines()
            lines[n] = json.dumps({**json.loads(lines[n]), "answer": answer}, ensure_ascii=False)
            tmp = f.with_suffix(".tmp")
            tmp.write_text("\n".join(lines) + "\n")
            tmp.replace(f)

    def purge(self, jobs: Path, foreign: tuple[str, ...]) -> None:
        """Delete diary pages and jobs of foreign voices older than keep_days."""
        limit = datetime.now().astimezone() - timedelta(days=self.keep_days)
        for f in self.folder.glob("????-??-??.jsonl"):
            if f.stem < f"{limit:%Y-%m-%d}":
                f.unlink(missing_ok=True)
        for p in jobs.glob("*/job.json"):
            try:
                job = json.loads(p.read_text())
                if job.get("who") in foreign and datetime.fromisoformat(job["created"]) < limit:
                    shutil.rmtree(p.parent, ignore_errors=True)
            except (OSError, ValueError, KeyError):
                continue

    def purge_loop(self, jobs: Path, foreign: tuple[str, ...]) -> None:
        while True:
            try:
                self.purge(jobs, foreign)
            except Exception:
                log.exception("cleaning up the kids mode failed")
            time.sleep(6 * 3600)
