"""Apps: parts of the server that can be left out. Each is a folder here with a function `create(host)`.

The rest of the server knows no app by name, and an app knows nothing of the server but its Host. So one can be added or
taken away without touching anything else. The part on the box is a component of its own, see docs/extend.md."""
from __future__ import annotations

import importlib
import time
from dataclasses import dataclass
from pathlib import Path
from typing import Callable, Optional, Protocol, runtime_checkable


@dataclass(frozen=True)
class Host:
    """Everything an app may use of the server."""
    data: Path                                   # its own folder, may not exist yet
    root: Path                                   # where the server is installed
    models: Path                                 # for models it fetches
    language: str                                # "de"
    owner: str                                   # what the owner is called, "" = not set
    acts: bool                                   # the brain has tools: it can read files and run commands
    transcribe: Callable[[Path], str]            # a sound file -> words
    voiceprint: Callable                         # samples (16 kHz) -> unit vector
    like_owner: Callable                         # unit vector -> similarity 0..1, or None if no voice is learned
    owner_min: float                             # similarity from which on it is the owner
    busy: Callable[[], bool]                     # somebody waits for an answer: heavy work has to pause
    think: Optional[Callable[[str, str], str]]   # (instructions, text) -> answer of the brain, which has no tools for it:
                                                 # for texts of strangers. None = this brain cannot promise that
    memory: Callable[[Path], object]             # the memory of a conversation of its own, kept in this file

    def wait_for_quiet(self) -> None:
        while self.busy():
            time.sleep(0.5)


@dataclass(frozen=True)
class Topic:
    """What a conversation is about that was started in an app."""
    instructions: str                            # added to those of the owner
    memory: object                               # from Host.memory
    play: Optional[Callable[[str, Path], str]] = None   # for [[play <key>]] in an answer: writes that sound to a WAV file.
                                                 # -> what the display shows meanwhile. LookupError(text to say) if there is none


@runtime_checkable
class App(Protocol):
    def start(self) -> None: ...                 # after the start of the server; long work in a thread of its own

    def routes(self, app, protected) -> None: ...   # adds its calls, below /api/box/<name>

    def topic(self, key: str) -> Topic: ...      # for `about=<name>:<key>`; LookupError(text to say) if there is none


def names() -> list[str]:
    return sorted(p.parent.name for p in Path(__file__).parent.glob("*/__init__.py"))


def load(host_for: Callable[[str], Host]) -> dict[str, App]:
    return {name: importlib.import_module(f"{__name__}.{name}").create(host_for(name)) for name in names()}
