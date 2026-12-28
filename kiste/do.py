"""Let the box or the app at the computer do something, for the agent that is answering a question from it right now:

    kiste do volume.down

    volume.up, volume.down, brightness.up, brightness.down
    open.meetings, open.dictations, open.settings, open.home
    open.setup       the page with the QR code for setting it up with the phone
    meeting.start    start recording a meeting
    server NAME      change to another server; with a wrong name it says which ones there are

It does it as soon as the answer has been read out. For several things call it several times, they are done in this order.
"""
from __future__ import annotations

import json
import os
import re
from pathlib import Path
from typing import Optional

from .commands import BOX, CAN_DICTATE, CAN_DO, CAN_DO_MORE, CAN_SWITCH, MOST, find_server

NO = {"late": "the question was recorded a while ago, nobody expects it any more. Say so",
      "update": "the box needs an update first. Say so",
      "one": "the box can only do one thing per answer until it gets an update. Say what is still missing",
      "most": f"{MOST} things per answer are the most",
      "other": "the app at the computer cannot do that, only the box. Say so",
      "short": "the recording was too short to check the voice. Ask to say it again in a whole sentence"}


class Wishes:
    """Two small files in the data folder: what the question allows, and what the agent wants."""

    def __init__(self, data: Path):
        self.allowed, self.wanted = data / "box-may", data / "box-do"

    def open(self, job: dict, who: str, late: bool) -> None:
        self.close()
        if (job.get("source") == "box" or job.get("does")) and who in ("owner", "short") and not job.get("about"):
            self.allowed.write_text("late" if late else "update" if job.get("can", 0) < CAN_DO else
                                    f"{who} {MOST if job['can'] >= CAN_DO_MORE else 1} {job['can']}\n{json.dumps(job.get('servers') or [])}\n{json.dumps(job.get('does') or [])}")

    def ask(self, what: str, name: str = "") -> Optional[str]:
        """Why it is not possible, or None. `name`: for "server"."""
        first, there, does = ((self.allowed.read_text() if self.allowed.exists() else "").split("\n") + ["", ""])[:3]
        may, most, can = (first.split() + ["", "", ""])[:3]
        if not may:
            return "no question from the box or the app is being answered right now"
        if may in ("late", "update") or (may == "short" and what in ("meeting.start", "server")):
            return NO[may]
        if (does := json.loads(does or "[]")) and what not in does:
            return NO["other"]
        if what == "open.dictations" and int(can) < CAN_DICTATE:
            return NO["update"]
        if len(self._wanted()) >= int(most):
            return NO["one" if most == "1" else "most"]
        if what == "server":
            if int(can) < CAN_SWITCH:
                return NO["update"]
            there = json.loads(there)
            if not there:
                return "the box knows only one server. More are added on the box: Settings, then Setup"
            if not (to := find_server(name, there)):
                return "no such server, or not clear which one. There are: " + ", ".join(
                    s["name"] + (" (in use)" if s["on"] else f" ({s['place']})" if s["place"] else "") for s in there)
            if to["on"]:
                return f"{to['name']} is the one in use already. Say so"
            what = f"server.{to['id']}"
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
        return [w for w in self.wanted.read_text().split() if w in BOX.values() or re.fullmatch(r"server\.\d+", w)] if self.wanted.exists() else []


def main(args: list[str] | None = None) -> int:
    from .settings import Settings
    what, *name = args or [""]
    if bool(name) != (what == "server") or what not in (*BOX.values(), "server"):
        print(__doc__.strip())
        return 2
    if why := Wishes(Settings(os.environ).data).ask(what, " ".join(name)):
        print(f"NOT possible: {why}.")
        return 1
    print("ok: it is done as soon as your answer has been read out")
    return 0
