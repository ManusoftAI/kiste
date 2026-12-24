"""Meetings: the box records them, here they become a transcript with speakers and minutes, and can be talked about.

store.py       the files of a meeting, its state, tidying up
transcript.py  who said what, with speakers.py
samples.py     what each of them sounded like, to give them their names
minutes.py     title and minutes
lang/          everything in the languages of the user
__main__.py    commands for the brain: name a speaker, delete a meeting ..."""
from __future__ import annotations

from pathlib import Path

from fastapi import HTTPException, Request

from kiste.apps import Host, Topic

from . import lang, samples
from .minutes import Minutes
from .store import Store, clock, read
from .transcript import Transcripts
from .worker import Worker

ENOUGH = 24_000   # letters of a meeting for a brain that cannot read files


class Meetings:
    def __init__(self, host: Host):
        self.host, self.texts = host, lang.of(host.language)
        self.store = Store(host.data)
        self.transcripts = Transcripts(self.store, host, self.texts)
        self.minutes = Minutes(self.store, host, self.texts)
        self.worker = Worker(self.store, self.transcripts, self.minutes)

    def start(self) -> None:
        self.worker.start()

    def routes(self, app, protected) -> None:
        @app.get("/api/box/meetings", dependencies=protected)
        def box_meetings(device: str = "") -> dict:
            # Then the box sounds its gong: title and minutes belong to it, if there will be any
            writing = {d.name for d in self.minutes.waiting()}
            return {"meetings": [m | {"done": m["done"] and m["id"] not in writing} for m in self.store.overview(device)]}

        @app.post("/api/box/meetings/{meeting}/{name}", dependencies=protected)
        async def box_meeting(request: Request, meeting: str, name: str, device: str = "") -> dict:
            try:
                if not await self.store.save(meeting, name, request.stream(), device):
                    raise HTTPException(413, "piece too large")
            except ValueError:
                raise HTTPException(404)
            if name == "end.json":
                self.worker.look()
            return {"ok": True}

    def topic(self, key: str) -> Topic:
        d = self.store.find(key)
        if not d:
            raise LookupError(self.texts.GONE)
        t = read(d / "transcript.json")
        state = self.store.state(d, t)
        command = f"cd {self.host.root} && .venv/bin/python -m {__name__}"
        if state in ("silent", "failed"):   # nothing to talk about, but it can be deleted
            about = self.texts.empty(self.host.owner, self.store.title(d) or self.texts.UNTITLED, self.store.when(d), state == "failed")
            if self.host.acts:
                about += self.texts.only_delete(command, d.name)
            return Topic(about, self.host.memory(self.store.talk(d)))
        if not t:
            raise LookupError(self.texts.NOT_YET)
        about = self.texts.about(self.host.owner, self.store.title(d) or self.texts.UNTITLED, self.store.when(d),
                                 clock(t.get("seconds", 0)), t.get("speakers") or [])
        if self.host.acts:
            about += self.texts.with_files(d, command, d.name) + self._voices(d, t)
        else:
            files = [f.read_text(encoding="utf-8") for f in (d / "minutes.md", d / "transcript.md") if f.exists()]
            about += self.texts.with_text("\n\n".join(files), ENOUGH)
        return Topic(about, self.host.memory(self.store.talk(d)), lambda key, path: self._play(d, key, path))

    def _voices(self, d: Path, t: dict) -> str:
        """How to find out together who spoke. Whoever spoke most comes first."""
        if not samples.there(d):
            return self.texts.NO_SOUND
        names, open_ = t.get("speakers") or [], t.get("unnamed") or []
        spoke = [sum(s["end"] - s["start"] for s in t["said"] if s["speaker"] == k) for k in range(len(names))]
        rows = [self.texts.voice(k + 1, names[k], clock(spoke[k]), len(samples.times(t, k)), k in open_)
                for k in sorted(range(len(names)), key=lambda k: -spoke[k])]
        return self.texts.voices("\n".join(rows), self.host.owner)

    def _play(self, d: Path, key: str, path: Path) -> str:
        """`2` = what speaker 2 sounds like, `2 3` = the third example of it."""
        speaker, _, example = key.partition(" ")
        names = read(d / "transcript.json").get("speakers") or []
        if not (speaker.isdecimal() and 1 <= int(speaker) <= len(names) and (example or "1").isdecimal()
                and samples.save(d, int(speaker) - 1, int(example or 1), path)):
            raise LookupError(self.texts.NO_SAMPLE)
        return names[int(speaker) - 1]


def create(host: Host) -> Meetings:
    return Meetings(host)
