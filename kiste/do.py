"""Let the box do something, for the agent that is answering a question from it right now:

    kiste do volume.down

    volume.up, volume.down, brightness.up, brightness.down
    open.meetings, open.settings, open.home
    open.setup       the page with the QR code for setting it up with the phone
    meeting.start    start recording a meeting

The box does it as soon as the answer has been read out. For several things call it several times, they are done in this order.
"""
from __future__ import annotations

import os
from pathlib import Path
from typing import Optional

from .commands import BOX, CAN_DO, CAN_DO_MORE, MOST

NO = {"late": "the question was recorded a while ago, nobody expects it any more. Say so",
      "update": "the box needs an update first. Say so",
      "one": "the box can only do one thing per answer until it gets an update. Say what is still missing",
      "most": f"{MOST} things per answer are the most",
      "short": "the recording was too short to check the voice. Ask to say it again in a whole sentence"}


class Wishes:
    """Two small files in the data folder: what the question allows, and what the agent wants."""

    def __init__(self, data: Path):
        self.allowed, self.wanted = data / "box-may", data / "box-do"

    def open(self, job: dict, who: str, late: bool) -> None:
        self.close()
        if job.get("source") == "box" and who in ("owner", "short") and not job.get("about"):
            self.allowed.write_text("late" if late else "update" if job.get("can", 0) < CAN_DO else
                                    f"{who} {MOST if job['can'] >= CAN_DO_MORE else 1}")

    def ask(self, what: str) -> Optional[str]:
        """Why it is not possible, or None."""
        may, _, most = (self.allowed.read_text() if self.allowed.exists() else "").partition(" ")
        if not may:
            return "no question from the box is being answered right now"
        if may in ("late", "update") or (may == "short" and what == "meeting.start"):
            return NO[may]
        if len(self._wanted()) >= int(most):
            return NO["one" if most == "1" else "most"]
        with self.wanted.open("a") as f:   # calls at the same time do not lose each other
            f.write(what + "\n")
        return None

    def close(self) -> Optional[str]:
        """What is wanted, as the box gets it. From here on nothing more is taken."""
        self.allowed.unlink(missing_ok=True)
        what = " ".join(self._wanted()[:MOST])
        self.wanted.unlink(missing_ok=True)
        return what or None

    def _wanted(self) -> list[str]:
        return [w for w in self.wanted.read_text().split() if w in BOX.values()] if self.wanted.exists() else []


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
