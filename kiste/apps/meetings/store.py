"""Recordings of meetings: the box sends them piece by piece, see docs/protocol.md. What becomes of them: transcript.py."""
from __future__ import annotations

import json
import logging
import re
import shutil
import time
import uuid
from datetime import datetime
from pathlib import Path
from typing import AsyncIterator, Optional

log = logging.getLogger("kiste.meetings")

MAX_PIECE = 10 * 1024 * 1024   # five minutes are about 1.5 MB
ID = re.compile(r"[0-9a-z][0-9a-z-]{0,39}")
KEEP_DAYS = 7                   # the recording; the transcript stays
MAX_TRIES = 5                   # for the transcript. A restart of the server counts, too
FORGET_DAYS = 60                # until then every box has seen that a meeting was deleted
LISTED = 40                     # the box shows no more
NAME = re.compile(r"meta\.json|\d{3}\.opus|end\.json")


def read(path: Path) -> dict:
    try:
        found = json.loads(path.read_text())
        return found if isinstance(found, dict) else {}
    except (OSError, ValueError):
        return {}


def write(path: Path, text: str) -> None:
    tmp = path.with_name(f".{path.name}.tmp")
    tmp.write_text(text, encoding="utf-8")
    tmp.replace(path)


def clock(seconds: float) -> str:
    s = int(seconds)
    return f"{s // 3600}:{s // 60 % 60:02}:{s % 60:02}" if s >= 3600 else f"{s // 60}:{s % 60:02}"


def readable(t: dict) -> str:
    """transcript.md from what is in transcript.json."""
    when = f" {datetime.fromtimestamp(t['started']):%Y-%m-%d %H:%M}" if t["started"] else ""
    lines = [f"# Meeting{when}", "", f"{clock(t['seconds'])} · {', '.join(dict.fromkeys(t['speakers'])) or '–'}"]
    for s in t["said"]:
        lines += ["", f"**{t['speakers'][s['speaker']]}** ({clock(s['start'])})  ", s["text"]]
    return "\n".join(lines) + "\n"


def rename(text: str, old: list[str], new: list[str]) -> str:
    """The people in a text get other names, all at the same moment: two may swap theirs."""
    names = {a: b for a, b in zip(old, new) if a != b}
    if not names:
        return text
    found = "|".join(re.escape(a) for a in sorted(names, key=len, reverse=True))
    return re.sub(rf"(?<!\w)(?:{found})(?!\w)", lambda m: names[m.group()], text)


def tries(d: Path, step: str = "") -> int:
    try:
        return int((d / f"tries{step and '-'}{step}").read_text())
    except (OSError, ValueError):
        return 0


def complete(d: Path) -> bool:
    """The transcript covers the whole recording: then the box may delete its copy."""
    t, ms = read(d / "transcript.json"), read(d / "end.json").get("ms")
    if not t or t.get("broken"):
        return False
    return ms is None or t.get("seconds", 0) * 1000 >= ms - 3000   # without ms it broke off, nobody knows how long it was


class Store:
    """One folder for each meeting. Besides what the box sent: transcript.json and .md, minutes.md, about.json (title, where
    it was filed). `gone` = deleted, only kept until the box has deleted its copy as well."""

    def __init__(self, folder: Path):
        self.folder = folder
        self.writing = ""   # the one whose transcript is being made

    def _folders(self) -> list[Path]:
        return [d for d in self.folder.glob("*") if ID.fullmatch(d.name) and d.is_dir()]

    def all(self) -> list[Path]:
        """Those that have arrived, oldest first."""
        return sorted(d for d in self._folders() if (d / "end.json").exists() and not (d / "gone").exists())

    def find(self, key: str) -> Optional[Path]:
        d = self.folder / key
        return d if ID.fullmatch(key) and d.is_dir() and not (d / "gone").exists() else None

    def talk(self, d: Path) -> Path:
        """Where the conversation about it is kept. Not in its folder: an answer may still come when that is deleted."""
        return self.folder / ".talk" / f"{d.name}.json"

    @staticmethod
    def title(d: Path) -> str:
        return read(d / "about.json").get("title") or ""

    @staticmethod
    def when(d: Path) -> str:
        t = read(d / "meta.json").get("t")
        return f"{datetime.fromtimestamp(t):%Y-%m-%d %H:%M}" if t else "?"

    @staticmethod
    def note(d: Path, **values: str) -> None:
        write(d / "about.json", json.dumps({**read(d / "about.json"), **values}, ensure_ascii=False))

    def name(self, d: Path, number: int, name: str) -> None:
        """Speaker `number` (from 1) is `name`, everywhere it is written. The same name twice is the same person: once it
        gets its real name, all of them do. With the name it has already it stays unknown, and nobody has to ask again."""
        name, t = re.sub(r"[\s*#]+", " ", name).strip()[:40], read(d / "transcript.json")
        old = t.get("speakers") or []
        if not name or not 1 <= number <= len(old):
            raise ValueError(f"no name, or no speaker {number}")
        same = [n == old[number - 1] and number - 1 in t.get("unnamed", []) for n in old]
        new = [name if k == number - 1 or same[k] else n for k, n in enumerate(old)]
        t |= {"speakers": new, "unnamed": [k for k in t.get("unnamed", []) if k != number - 1]}
        write(d / "transcript.md", readable(t))
        write(d / "transcript.json", json.dumps(t, ensure_ascii=False, indent=1))
        if old[number - 1] in new and new != old:   # which of the two is meant in the minutes?
            return
        if (d / "minutes.md").exists():
            write(d / "minutes.md", rename((d / "minutes.md").read_text(encoding="utf-8"), old, new))
        if title := self.title(d):
            self.note(d, title=rename(title, old, new))

    def delete(self, d: Path) -> None:
        (d / "gone").touch()   # first: from now on it is gone, whatever happens
        for f in d.iterdir():
            if f.name not in ("gone", "box.json"):
                f.unlink()
        self.talk(d).unlink(missing_ok=True)
        log.info("meeting %s deleted", d.name)

    def _days_left(self, d: Path) -> int:
        """Until the recording is deleted. It counts from its arrival, the clock of the box may have been wrong."""
        arrived = (d / "end.json").stat().st_mtime
        return max(0, int((arrived + KEEP_DAYS * 86400 - time.time() + 86399) // 86400))

    def state(self, d: Path, t: dict) -> str:
        """gone, arriving, waiting, writing, failed, silent (nobody spoke), names (it is open who spoke) or ready."""
        if not (d / "end.json").exists():
            return "arriving"
        if not t:
            return "writing" if d.name == self.writing else "failed" if tries(d) >= MAX_TRIES else "waiting"
        return "silent" if not t.get("said") else "names" if t.get("unnamed") else "ready"

    def overview(self, device: str = "") -> list[dict]:
        """Newest first. A box gets its own ones, and those nobody knows the box of."""
        out, gone = [], []
        for d in self._folders():
            try:
                if device and read(d / "box.json").get("device", device) != device:
                    continue
                if (d / "gone").exists():
                    gone.append({"id": d.name, "t": 0, "s": 0, "state": "gone", "days": -1, "done": True})
                    continue
                t, end = read(d / "transcript.json"), read(d / "end.json")
                state = self.state(d, t)
                out.append({"id": d.name, "t": read(d / "meta.json").get("t") or 0,
                            "s": round(end["ms"] / 1000) if end.get("ms") else t.get("seconds", 0), "state": state,
                            "days": self._days_left(d) if state != "arriving" and any(d.glob("*.opus")) else -1,
                            "title": self.title(d), "done": complete(d)})
            except OSError:   # deleted at this moment
                continue
        out = sorted(out, key=lambda m: (m["t"], m["id"]), reverse=True)[:LISTED]
        return out + sorted(gone, key=lambda m: m["id"], reverse=True)[:LISTED - len(out)] if device else out

    def purge(self) -> None:
        """Delete recordings that are old enough and written down as a whole. If nobody spoke, nothing is left of it."""
        for f in self.folder.glob(".talk/*.json"):
            if not self.find(f.stem):
                f.unlink(missing_ok=True)
        for d in self._folders():
            try:
                if (d / "gone").exists():
                    if time.time() - (d / "gone").stat().st_mtime > FORGET_DAYS * 86400:
                        shutil.rmtree(d)
                elif (d / "end.json").exists() and self._days_left(d) == 0 and complete(d):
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
            if (d / "gone").exists():   # sent once more because our answer got lost
                return True
            tmp.replace(d / name)
            if name == "meta.json" and (device := re.sub(r"[^\w-]", "", device)[:40]):
                (d / "box.json").write_text(json.dumps({"device": device}))
            return True
        finally:
            tmp.unlink(missing_ok=True)
