"""Let the box do something, for the agent that is answering a question from it right now:

    kiste do volume.down

    volume.up, volume.down, brightness.up, brightness.down
    open.meetings, open.settings, open.home
    open.setup       the page with the QR code for setting it up with the phone
    meeting.start    start recording a meeting

The box does it as soon as the answer has been read out, one thing per answer: the last one counts.
"""
from __future__ import annotations

import os
from pathlib import Path
from typing import Optional

from .commands import BOX, CAN_DO

NO = {"late": "the question was recorded a while ago, nobody expects it any more. Say so",
      "update": "the box needs an update first. Say so",
      "short": "the recording was too short to check the voice. Ask to say it again in a whole sentence"}


class Wishes:
    """Two small files in the data folder: what the question allows, and what the agent wants."""

    def __init__(self, data: Path):
        self.allowed, self.wanted = data / "box-may", data / "box-do"

    def open(self, job: dict, who: str, late: bool) -> None:
        self.close()
        if job.get("source") == "box" and who in ("owner", "short") and not job.get("about"):
            self.allowed.write_text("late" if late else "update" if job.get("can", 0) < CAN_DO else who)

    def ask(self, what: str) -> Optional[str]:
        """Why it is not possible, or None."""
        may = self.allowed.read_text().strip() if self.allowed.exists() else ""
        if not may:
            return "no question from the box is being answered right now"
        if may in ("late", "update") or (may == "short" and what == "meeting.start"):
            return NO[may]
        self.wanted.write_text(what)
        return None

    def close(self) -> Optional[str]:
        """What is wanted. From here on nothing more is taken."""
        self.allowed.unlink(missing_ok=True)
        what = self.wanted.read_text().strip() if self.wanted.exists() else ""
        self.wanted.unlink(missing_ok=True)
        return what if what in BOX.values() else None


def main(args: list[str] | None = None) -> int:
    from .settings import Settings
    if len(args or []) != 1 or args[0] not in BOX.values():
        print(__doc__.strip())
        return 2
    if why := Wishes(Settings(os.environ).data).ask(args[0]):
        print(f"NOT possible: {why}.")
        return 1
    print("ok: the box does it as soon as your answer has been read out")
    return 0
