"""Title and minutes of a meeting, made by the brain. What people say there is the text of strangers: the brain gets no
tools for it. One that cannot promise that (Host.think is None) is not asked, minutes are then only made in conversation."""
from __future__ import annotations

import logging
import re

from .store import MAX_TRIES, read, rename, tries, write

log = logging.getLogger("kiste.meetings")

TITLE = 40
PART, SMALL_PART = 150_000, 12_000   # letters at a time: about three hours, and what a small model of your own can take


class Minutes:
    def __init__(self, store, host, texts):
        self.store, self.host, self.texts = store, host, texts

    def waiting(self) -> list:
        if not self.host.think:
            return []
        return [d for d in self.store.all() if read(d / "transcript.json").get("said") and not (d / "minutes.md").exists()
                and tries(d, "minutes") < MAX_TRIES]

    def make(self, d) -> None:
        try:
            self._make(d)
        except Exception as e:
            if getattr(e, "kind", "") != "limit":   # a used up quota is not the fault of this meeting
                write(d / "tries-minutes", str(tries(d, "minutes") + 1))
            raise

    def _make(self, d) -> None:
        names = read(d / "transcript.json").get("speakers") or []
        self.host.wait_for_quiet()
        text = (d / "transcript.md").read_text(encoding="utf-8")
        size = PART if self.host.acts else SMALL_PART
        parts = [text[i:i + size] for i in range(0, len(text), size)]
        if len(parts) > 1:
            parts = ["\n\n".join(self.host.think(self.texts.PART, p) for p in parts)]
        title, body = self.split(self.host.think(self.texts.MINUTES, parts[0]))
        if not body:
            raise RuntimeError("the brain wrote no minutes")
        now = read(d / "transcript.json").get("speakers")
        if now is None:   # deleted while the brain was writing
            return
        title, body = rename(title, names, now), rename(body, names, now)   # named while the brain was writing
        write(d / "minutes.md", f"# {title}\n\n{body}\n")
        if not self.store.title(d):
            self.store.note(d, title=title)
        (d / "tries-minutes").unlink(missing_ok=True)
        log.info("meeting %s: minutes written", d.name)

    @staticmethod
    def split(answer: str) -> tuple[str, str]:
        """The first line is the title."""
        first, _, body = answer.strip().partition("\n")
        title = re.sub(r"\s+", " ", re.sub(r"^[#*\s]+|[*\s.]+$", "", first))
        title = re.sub(r"^(Titel|Title):\s*", "", title).strip("\"„“”*")
        if len(title) > TITLE:
            title = title[:TITLE].rsplit(" ", 1)[0] + " …"
        return title, body.strip()
