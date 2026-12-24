"""Recordings of meetings: the box sends them piece by piece, see docs/protocol.md. What becomes of them: transcript.py."""
from __future__ import annotations

import json
import logging
import re
import shutil
import time
import uuid
from pathlib import Path
from typing import AsyncIterator

log = logging.getLogger("kiste.meetings")

MAX_PIECE = 10 * 1024 * 1024   # five minutes are about 1.5 MB
ID = re.compile(r"[0-9a-z][0-9a-z-]{0,39}")
KEEP_DAYS = 7                   # the recording; the transcript stays
MAX_TRIES = 5                   # for the transcript. A restart of the server counts, too
LISTED = 40                     # the box shows no more
NAME = re.compile(r"meta\.json|\d{3}\.opus|end\.json")


def read(path: Path) -> dict:
    try:
        found = json.loads(path.read_text())
        return found if isinstance(found, dict) else {}
    except (OSError, ValueError):
        return {}


def tries(d: Path) -> int:
    try:
        return int((d / "tries").read_text())
    except (OSError, ValueError):
        return 0


def complete(d: Path) -> bool:
    """The transcript covers the whole recording: then the box may delete its copy."""
    t, ms = read(d / "transcript.json"), read(d / "end.json").get("ms")
    if not t or t.get("broken"):
        return False
    return ms is None or t.get("seconds", 0) * 1000 >= ms - 3000   # without ms it broke off, nobody knows how long it was


class Meetings:
    def __init__(self, data: Path):
        self.folder = data / "meetings"
        self.writing = ""   # the one whose transcript is being made

    def _all(self) -> list[Path]:
        return [d for d in self.folder.glob("*") if ID.fullmatch(d.name) and d.is_dir()]

    def _days_left(self, d: Path) -> int:
        """Until the recording is deleted. It counts from its arrival, the clock of the box may have been wrong."""
        arrived = (d / "end.json").stat().st_mtime
        return max(0, int((arrived + KEEP_DAYS * 86400 - time.time() + 86399) // 86400))

    def _state(self, d: Path, t: dict) -> str:
        """arriving, waiting, writing, failed, silent (nobody spoke), names (it is open who spoke) or ready."""
        if not (d / "end.json").exists():
            return "arriving"
        if not t:
            return "writing" if d.name == self.writing else "failed" if tries(d) >= MAX_TRIES else "waiting"
        return "silent" if not t.get("said") else "names" if t.get("unnamed") else "ready"

    def overview(self, device: str = "") -> list[dict]:
        """Newest first. A box gets its own ones, and those nobody knows the box of."""
        out = []
        for d in self._all():
            try:
                if device and read(d / "box.json").get("device", device) != device:
                    continue
                t, end = read(d / "transcript.json"), read(d / "end.json")
                state = self._state(d, t)
                out.append({"id": d.name, "t": read(d / "meta.json").get("t") or 0,
                            "s": round(end["ms"] / 1000) if end.get("ms") else t.get("seconds", 0), "state": state,
                            "days": self._days_left(d) if state != "arriving" and any(d.glob("*.opus")) else -1,
                            "done": complete(d)})
            except OSError:   # deleted at this moment
                continue
        return sorted(out, key=lambda m: (m["t"], m["id"]), reverse=True)[:LISTED]

    def purge(self) -> None:
        """Delete recordings that are old enough and written down as a whole. If nobody spoke, nothing is left of it."""
        for d in self._all():
            try:
                if (d / "end.json").exists() and self._days_left(d) == 0 and complete(d):
                    if not read(d / "transcript.json").get("said"):
                        shutil.rmtree(d)
                        log.info("meeting %s deleted, nobody spoke", d.name)
                    elif pieces := list(d.glob("[0-9][0-9][0-9].opus")):
                        for piece in pieces:
                            piece.unlink()
                        log.info("meeting %s: recording deleted, the transcript stays", d.name)
            except OSError as e:
                log.warning("meeting %s: cannot tidy up: %s", d.name, e)

    async def save(self, meeting: str, name: str, chunks: AsyncIterator[bytes], device: str = "") -> bool:
        """One file, whole or not at all. The same one again replaces it: the box repeats it when our answer got lost.
        False = too large. Nothing is missing once end.json is there, it comes last."""
        if not ID.fullmatch(meeting) or not NAME.fullmatch(name):
            raise ValueError("no meeting")
        d = self.folder / meeting
        d.mkdir(parents=True, exist_ok=True)
        tmp, size = d / f".{uuid.uuid4().hex}", 0
        try:
            with tmp.open("wb") as f:
                async for chunk in chunks:
                    size += len(chunk)
                    if size > MAX_PIECE:
                        return False
                    f.write(chunk)
            tmp.replace(d / name)
            if name == "meta.json" and (device := re.sub(r"[^\w-]", "", device)[:40]):
                (d / "box.json").write_text(json.dumps({"device": device}))
            return True
        finally:
            tmp.unlink(missing_ok=True)
