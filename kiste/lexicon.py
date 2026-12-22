"""Pronunciation lists: "Server = Sörwer" makes a voice that knows one language only say foreign words right.

Used are the list of the language (kiste/lang/<code>/pronunciation.txt) and your own (config/pronunciation.txt), which
wins. Both are read again as soon as they change, without a restart. Format, see the head of the lists:
- whole words, also in compounds with a hyphen ("PV-Anlage")
- words in CAPITALS only exactly like that ("HA", not "ha"), all others in any case
- "Word = Word" in your own list switches an entry of the language off
"""
from __future__ import annotations

import logging
import re
import threading
from pathlib import Path

log = logging.getLogger("kiste.lexicon")


def read(path: Path) -> dict[str, str]:
    entries = {}
    for raw in path.read_text(encoding="utf-8").splitlines():
        word, equals, say = (p.strip() for p in raw.partition("="))
        if equals and word and say and not word.startswith("#"):
            entries[word if word.isupper() else word.lower()] = say
    return entries


class Lexicon:
    def __init__(self, *files: Path):
        self.files = files   # later ones win
        self._lock = threading.Lock()
        self._seen: object = None
        self._rx: re.Pattern | None = None
        self._entries: dict[str, str] = {}

    def _load(self) -> tuple[re.Pattern | None, dict[str, str]]:
        with self._lock:
            seen = [(f, f.stat().st_mtime_ns) for f in self.files if f.is_file()]
            if seen != self._seen:
                entries: dict[str, str] = {}
                for f, _ in seen:
                    entries |= read(f)
                words = sorted(entries, key=len, reverse=True)   # "Home Assistant" before "Assistant"
                alts = "|".join(re.escape(w) if w.isupper() else f"(?i:{re.escape(w)})" for w in words)
                self._rx = re.compile(rf"(?<!\w)(?:{alts})(?!\w)") if words else None
                self._entries, self._seen = entries, seen
                log.info("pronunciation: %d entries", len(words))
            return self._rx, self._entries

    def apply(self, text: str) -> str:
        rx, entries = self._load()
        if rx is None:
            return text
        return rx.sub(lambda m: entries.get(m[0]) or entries.get(m[0].lower(), m[0]), text)
