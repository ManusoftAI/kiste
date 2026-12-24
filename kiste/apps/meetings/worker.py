"""Works through the meetings in the background, one after the other."""
from __future__ import annotations

import logging
import threading

log = logging.getLogger("kiste.meetings")


class Worker:
    def __init__(self, store, transcripts, minutes):
        self.store, self.transcripts, self.minutes = store, transcripts, minutes
        self._news = threading.Event()

    def start(self) -> None:
        threading.Thread(target=self._work, daemon=True).start()

    def look(self) -> None:
        self._news.set()

    def _work(self) -> None:
        while True:
            self.round()
            self._news.wait(3600)
            self._news.clear()

    def round(self) -> None:
        for step in (self.transcripts, self.minutes):
            for d in step.waiting():
                try:
                    self.store.writing = d.name if step is self.transcripts else ""
                    step.make(d)
                except Exception:   # the next one may work; this one is tried again later
                    log.exception("meeting %s: failed", d.name)
                finally:
                    self.store.writing = ""
        self.store.purge()
