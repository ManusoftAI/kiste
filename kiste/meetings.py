"""Recordings of meetings: the box sends them piece by piece, see docs/protocol.md."""
from __future__ import annotations

import re
import uuid
from pathlib import Path
from typing import AsyncIterator

MAX_PIECE = 10 * 1024 * 1024   # five minutes are about 1.5 MB
ID = re.compile(r"[0-9a-z][0-9a-z-]{0,39}")
NAME = re.compile(r"meta\.json|\d{3}\.opus|end\.json")


class Meetings:
    def __init__(self, data: Path):
        self.folder = data / "meetings"

    async def save(self, meeting: str, name: str, chunks: AsyncIterator[bytes]) -> bool:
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
            return True
        finally:
            tmp.unlink(missing_ok=True)
