"""Dictated to a device that has no cursor, such as the box: the text appears on the computer the owner is sitting at.

The app on that computer keeps a call open. If there is a text it only learns the id, and has to fetch the text at once: a computer
that wakes up an hour later must not write into whatever is open then. If nobody takes it, the text is with the dictations as always.
"""
from __future__ import annotations

import threading
import time
from collections import OrderedDict
from dataclasses import dataclass, field

IDLE_MAX_S = 30 * 60   # nobody has touched this computer for so long: the owner is somewhere else
TAKEN_S = 3.0          # so long it has to answer
WRITTEN_S = 4.0        # and then to insert it
BETWEEN_S = 2.0        # between two calls it is there all the same


@dataclass(eq=False)
class Seat:
    device: str
    idle: float
    since: float = field(default_factory=time.monotonic)
    key: str = ""

    def untouched(self) -> float:
        return self.idle + time.monotonic() - self.since


@dataclass
class Offer:
    text: str
    device: str
    enter: bool = False   # press the key after it
    taken: bool = False
    written: bool | None = None


class Cursors:
    def __init__(self):
        self._changed = threading.Condition()
        self._seats: list[Seat] = []
        self._offers: dict[str, Offer] = {}
        self._left: dict[str, float] = {}           # when a computer ended its last call
        self._done: OrderedDict[str, str] = OrderedDict()   # an upload that is repeated must not be written twice

    def wait(self, device: str, idle: float, seconds: float) -> str:
        """For the computer: the id of a text that belongs there, or nothing. `idle`: seconds since somebody has touched it."""
        seat = Seat(device, max(0.0, idle))
        with self._changed:
            self._seats.append(seat)
            self._changed.notify_all()
            self._changed.wait_for(lambda: seat.key, seconds)
            self._seats.remove(seat)
            self._left[device] = time.monotonic()
            return seat.key

    def take(self, key: str) -> Offer | None:
        """None: too late, or somebody else has it."""
        with self._changed:
            offer = self._offers.get(key)
            if not offer or offer.taken:
                return None
            offer.taken = True
            self._changed.notify_all()
            return offer

    def written(self, key: str, fine: bool) -> None:
        with self._changed:
            if offer := self._offers.get(key):
                offer.written = fine
                self._changed.notify_all()

    def ready(self, sender: str = "") -> bool:
        with self._changed:
            return self._best(sender) is not None or self._comes_back(sender)

    def name(self, sender: str = "") -> str:
        """Of the computer a text would go to now, to be shown."""
        with self._changed:
            if seat := self._best(sender):
                return seat.device
            left = [(at, device) for device, at in self._left.items() if device != sender and time.monotonic() - at < BETWEEN_S]
            return max(left)[1] if left else ""

    def insert(self, key: str, text: str, sender: str = "", enter: bool = False) -> str:
        """The name of the computer that has it now, empty if there was none."""
        with self._changed:
            if key in self._done:
                return self._done[key]
            if key in self._offers:   # the same upload a second time, while the first one is still at it
                self._changed.wait_for(lambda: key not in self._offers, TAKEN_S + WRITTEN_S)
                return self._done.get(key, "")
            if self._best(sender) is None and self._comes_back(sender):
                self._changed.wait_for(lambda: self._best(sender) is not None, BETWEEN_S)
            if (seat := self._best(sender)) is None:
                return ""
            offer = self._offers[key] = Offer(text, seat.device, enter)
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

    def _best(self, sender: str) -> Seat | None:
        """The one that was used last."""
        there = [s for s in self._seats if not s.key and s.device != sender and s.untouched() < IDLE_MAX_S]
        return min(there, key=Seat.untouched, default=None)

    def _comes_back(self, sender: str) -> bool:
        return any(time.monotonic() - at < BETWEEN_S for device, at in self._left.items() if device != sender)
