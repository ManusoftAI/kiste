"""What is remembered between two questions: the running conversation and answers the owner did not hear to the end."""
from __future__ import annotations

import json
import logging
import threading
import time
from pathlib import Path
from typing import Optional

log = logging.getLogger("kiste.conversation")


class SessionMemory:
    """For brains that remember by themselves: only the id of the session is kept, on disk. Two answers can be worked on at the
    same time, each in a session of its own. The first to finish is gone on with, the other one is told to it (meanwhile)."""

    MEANWHILE = 5   # answers at most

    def __init__(self, file: Path, idle_min: float):
        self.file, self.idle_min = file, idle_min
        self._lock = threading.Lock()

    def load(self) -> dict:
        try:
            state = json.loads(self.file.read_text())
        except (OSError, ValueError):   # missing or broken: a new conversation instead of an error for every question
            return {}
        return state if isinstance(state, dict) else {}

    def save(self, state: dict) -> None:
        self.file.parent.mkdir(parents=True, exist_ok=True)
        tmp = self.file.with_suffix(".tmp")
        tmp.write_text(json.dumps(state, indent=1))
        tmp.replace(self.file)

    @property
    def last_used(self) -> float:
        return self.load().get("last_used", 0)

    def session(self) -> Optional[str]:
        """The session to go on with, None if there is none or it has idled out."""
        state = self.load()
        if time.time() - state.get("last_used", 0) > self.idle_min * 60:
            return None
        return state.get("session_id") or None

    def history(self) -> tuple:
        return ()

    def mark(self) -> Optional[str]:
        """Where the conversation is right now, for remember()."""
        return self.load().get("session_id")

    def meanwhile(self) -> tuple:
        """(question, answer) pairs the running session does not know."""
        notes = self.load().get("meanwhile")
        return tuple((str(q), str(a)) for q, a in notes) if isinstance(notes, list) else ()

    def remember(self, question: str, answer: str, session: Optional[str], since: object = ..., told: int = 0) -> None:
        """since: the mark() from before the answer. told: how many of meanwhile() the brain has been told with the question."""
        with self._lock:
            state, notes = self.load(), list(self.meanwhile())
            if since is not ... and state.get("session_id") != since:
                notes = [*notes, (question[:1500], answer[:4000])][-self.MEANWHILE:]
                session = state.get("session_id")
            else:
                notes = notes[told:]
            self.save({"session_id": session, "last_used": time.time(), **({"meanwhile": notes} if notes else {})})

    def reset(self) -> None:
        with self._lock:
            self.save({})


class HistoryMemory:
    """For brains without a memory: the last questions and answers, kept in RAM and sent along."""

    def __init__(self, idle_min: float, turns: int = 6):
        self.idle_min, self.turns = idle_min, turns
        self._lock = threading.Lock()
        self._turns: list[tuple[str, str]] = []
        self.last_used = 0.0

    def session(self) -> None:
        return None

    def history(self) -> tuple:
        with self._lock:
            if time.time() - self.last_used > self.idle_min * 60:
                self._turns.clear()
            return tuple(self._turns)

    def mark(self) -> None:
        return None

    def meanwhile(self) -> tuple:
        return ()

    def remember(self, question: str, answer: str, session: Optional[str], since: object = ..., told: int = 0) -> None:
        with self._lock:
            self._turns.append((question, answer))
            del self._turns[:-self.turns]
            self.last_used = time.time()

    def reset(self) -> None:
        with self._lock:
            self._turns.clear()
            self.last_used = time.time()


class Interruptions:
    """The owner cut an answer short. The next question tells the brain what was not heard; if that recording fails
    (too short, unknown voice, nothing understood), the note waits here for the next valid one."""

    MAX_AGE_S = 30 * 60

    def __init__(self, file: Path):
        self.file = file
        self._lock = threading.Lock()

    def goes_on(self, job_id: str, part: int) -> None:
        """The box fetches the rest of the answer after all, since nothing was said in between."""
        with self._lock:
            try:
                cut = json.loads(self.file.read_text())
            except (OSError, ValueError):
                return
            if cut.get("job") == job_id and part > int(cut.get("heard") or 0):
                self.file.write_text(json.dumps({**cut, "heard": part}))

    def keep(self, cut: dict) -> None:
        with self._lock:
            self._keep(cut)

    def take(self) -> Optional[dict]:
        with self._lock:
            return self._take()

    def _keep(self, cut: dict) -> None:
        try:
            self.file.write_text(json.dumps({**cut, "at": time.time()}))
        except OSError:
            log.exception("could not keep the interruption")

    def _take(self) -> Optional[dict]:
        try:
            cut = json.loads(self.file.read_text())
            self.file.unlink()
        except (OSError, ValueError):
            return None
        if time.time() - float(cut.get("at") or 0) > self.MAX_AGE_S:
            return None
        return cut
