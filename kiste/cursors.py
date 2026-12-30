"""Dictated to a device that has no cursor, such as the box: the text appears on the computer the owner is sitting at.

The app on that computer keeps a call open. If there is a text it only learns the id, and has to fetch the text at once: a computer
that wakes up an hour later must not write into whatever is open then. If nobody takes it, the text is with the dictations as always.

Of several computers it is the one used last, unless the owner has chosen one: for this text by saying so, or on the box for all of
them. A chosen one that is not there is never replaced by another. An app keeps its choice itself and names the computer with every
text, because without one it writes here.

Before the brain corrects a text it may want to know what stands there: `look` asks the computer for a place, see Place in dictation.py. It
then calls again, and gets the text like any other.
"""
from __future__ import annotations

import json
import logging
import threading
import time
import uuid
from collections import OrderedDict
from dataclasses import dataclass, field
from pathlib import Path
from typing import Optional

from .dictation import Place

log = logging.getLogger("kiste.cursors")

IDLE_MAX_S = 30 * 60   # nobody has touched this computer for so long: the owner is somewhere else
TAKEN_S = 3.0          # so long it has to answer
WRITTEN_S = 4.0        # and then to insert it
LOOKED_S = 1.5         # to say what is marked there
BETWEEN_S = 2.0        # between two calls it is there all the same
CHOSEN_S = 30 * 60     # without a dictation for so long the choice on the box is forgotten, nobody remembers it either
SPEAKING_S = 5 * 60    # but not for a text that was begun while the choice was still on the display


def shown(device: str) -> str:
    return device[:1].upper() + device[1:20]


@dataclass(eq=False)
class Seat:
    device: str
    idle: float
    since: float = field(default_factory=time.monotonic)
    key: str = ""
    looks: bool = False   # it can say what stands there
    look: bool = False    # and is asked for that now, not to write

    def untouched(self) -> float:
        return self.idle + time.monotonic() - self.since


@dataclass
class Offer:
    text: str
    device: str
    enter: bool = False   # press the key after it
    taken: bool = False
    written: bool | None = None
    change: str = ""      # what happens to what stands there, see write() in dictation.py


class Cursors:
    def __init__(self, file: Path | None = None):
        self._changed = threading.Condition()
        self._file = file
        self._chosen: dict[str, dict] = self._load()   # {box: {"to": computer, "at": Unix time of the last use}}
        self._seats: list[Seat] = []
        self._offers: dict[str, Offer] = {}
        self._looks: dict[str, tuple[str, Optional[Place]]] = {}   # {key: (computer, what it said)}
        self._left: dict[str, float] = {}           # when a computer ended its last call
        self._done: OrderedDict[str, str] = OrderedDict()   # an upload that is repeated must not be written twice

    def wait(self, device: str, idle: float, seconds: float, looks: bool = False) -> Seat:
        """For the computer: `key` is the id of a text that belongs there, or empty. `idle`: seconds since somebody has touched it."""
        seat = Seat(device, max(0.0, idle), looks=looks)
        with self._changed:
            self._seats.append(seat)
            self._changed.notify_all()
            self._changed.wait_for(lambda: seat.key, seconds)
            self._seats.remove(seat)
            self._left[device] = time.monotonic()
            return seat

    def take(self, key: str) -> Offer | None:
        """None: too late, or somebody else has it."""
        with self._changed:
            offer = self._offers.get(key)
            if not offer or offer.taken:
                return None
            offer.taken = True
            self._changed.notify_all()
            return offer

    def look(self, sender: str = "", to: str = "") -> Optional[Place]:
        """What stands there and is marked on the computer a text would go to now. None: it cannot say that, or not in time."""
        with self._changed:
            to = to or self._choice(sender, CHOSEN_S + SPEAKING_S)
            if self._best(sender, to) is None and self._comes_back(sender, to):
                self._changed.wait_for(lambda: self._best(sender, to) is not None, BETWEEN_S)
            if (seat := self._best(sender, to)) is None or not seat.looks:
                return None
            key = str(uuid.uuid4())
            self._looks[key] = (seat.device, None)
            seat.key, seat.look = key, True
            self._changed.notify_all()
            try:
                self._changed.wait_for(lambda: self._looks[key][1], LOOKED_S)
            finally:
                _, place = self._looks.pop(key)
            return place

    def looked(self, key: str, said: dict) -> bool:
        with self._changed:
            if key not in self._looks:
                return False
            device = self._looks[key][0]
            self._looks[key] = (device, Place.of(said, device))
            self._changed.notify_all()
            return True

    def written(self, key: str, fine: bool) -> None:
        with self._changed:
            if offer := self._offers.get(key):
                offer.written = fine
                self._changed.notify_all()

    def ready(self, sender: str = "", to: str = "") -> bool:
        with self._changed:
            to = to or self._choice(sender, CHOSEN_S + SPEAKING_S)
            return self._best(sender, to) is not None or self._comes_back(sender, to)

    def name(self, sender: str = "") -> str:
        """Of the computer a text would go to now, to be shown."""
        with self._changed:
            if to := self._choice(sender):
                return to
            if seat := self._best(sender):
                return seat.device
            left = [(at, device) for device, at in self._left.items() if device != sender and time.monotonic() - at < BETWEEN_S]
            return max(left)[1] if left else ""

    def names(self, sender: str = "") -> list[str]:
        """All that are there, always in the same order."""
        with self._changed:
            return sorted({s.device for s in self._seats if s.device != sender}
                          | {device for device, at in self._left.items() if device != sender and time.monotonic() - at < BETWEEN_S})

    def chosen(self, sender: str) -> str:
        """The computer that was chosen on this box, empty: the one used last."""
        with self._changed:
            return self._choice(sender)

    def choose(self, sender: str, to: str) -> None:
        with self._changed:
            self._chosen.pop(sender, None)
            if to:
                self._chosen[sender] = {"to": to, "at": time.time()}
            self._save()

    def insert(self, key: str, text: str, sender: str = "", enter: bool = False, to: str = "", change: str = "") -> str:
        """The name of the computer that has it now, empty if there was none. `to`: only this one."""
        with self._changed:
            if not to and (to := self._choice(sender, CHOSEN_S + SPEAKING_S)):
                self._chosen[sender]["at"] = time.time()
                self._save()
            if key in self._done:
                return self._done[key]
            if key in self._offers:   # the same upload a second time, while the first one is still at it
                self._changed.wait_for(lambda: key not in self._offers, TAKEN_S + WRITTEN_S)
                return self._done.get(key, "")
            if self._best(sender, to) is None and self._comes_back(sender, to):
                self._changed.wait_for(lambda: self._best(sender, to) is not None, BETWEEN_S)
            if (seat := self._best(sender, to)) is None:
                return ""
            offer = self._offers[key] = Offer(text, seat.device, enter, change=change)
            seat.key = key
            self._changed.notify_all()
            try:
                if self._changed.wait_for(lambda: offer.taken, TAKEN_S):
                    self._changed.wait_for(lambda: offer.written is not None, WRITTEN_S)
            finally:
                del self._offers[key]
                self._done[key] = offer.device if offer.written else ""
                while len(self._done) > 200:
                    self._done.popitem(last=False)
                self._changed.notify_all()
            return self._done[key]

    def _best(self, sender: str, to: str = "") -> Seat | None:
        """The one that was used last, or the chosen one, no matter when it was used."""
        there = [s for s in self._seats if not s.key and s.device != sender and (s.device == to if to else s.untouched() < IDLE_MAX_S)]
        return min(there, key=Seat.untouched, default=None)

    def _comes_back(self, sender: str, to: str = "") -> bool:
        return any(time.monotonic() - at < BETWEEN_S for device, at in self._left.items() if device != sender and to in ("", device))

    def _choice(self, sender: str, lasts: float = CHOSEN_S) -> str:
        if not (one := self._chosen.get(sender)):
            return ""
        if not 0 <= time.time() - one["at"] < lasts:
            del self._chosen[sender]
            self._save()
            return ""
        return one["to"]

    def _load(self) -> dict[str, dict]:
        """Kept in a file: after a restart of the server a text must not go somewhere else without a word."""
        try:
            return {k: {"to": str(v["to"]), "at": float(v["at"])} for k, v in json.loads(self._file.read_text(encoding="utf-8")).items()}
        except (AttributeError, OSError, ValueError, KeyError, TypeError):
            return {}

    def _save(self) -> None:
        if not self._file:
            return
        try:
            part = self._file.with_suffix(".part")
            part.write_text(json.dumps(self._chosen), encoding="utf-8")
            part.replace(self._file)
        except OSError as e:
            log.warning("the chosen computer is not kept: %s", e)
