"""The interfaces between the server and everything that can be exchanged.

An adapter is one Python file with a function `create(settings)` that returns an object with one of the shapes below.
The built-in ones in kiste/adapters are found and loaded exactly like your own (see registry.py), so they are the best
examples to copy. Nothing here depends on a vendor.

Rules for all adapters
- Constructors are cheap. Load models in `load()`, which runs in the background after the start.
- Methods may be called from several threads. Block as long as you need; never swallow errors, raise them.
- Read settings only through `settings`, never write secrets to the log or into error texts.
"""
from __future__ import annotations

import threading
from dataclasses import dataclass, field
from pathlib import Path
from typing import Callable, Iterator, Optional, Protocol, Union, runtime_checkable

# ------------------------------------------------------------------ setting up a brain

FOUND, INSTALL, LOCAL, ELSEWHERE = range(4)   # the order in which `kiste setup` offers them


@dataclass(frozen=True)
class Offer:
    """One line of the question "Who answers?"."""
    name: str            # of the adapter, or one of BrainSetup.names
    title: str
    note: str
    order: int
    ready: bool = False  # it is there: may be suggested, and taken without asking


@runtime_checkable
class BrainSetup(Protocol):
    """Optional, as SETUP in the file of a brain: what `kiste setup`, `kiste doctor` and `voice-resume` know about it. A program on this computer only
    needs SETUP = AgentProgram(...) from agent_setup.py. Whatever goes wrong: raise terminal.Stop, the text says what to do."""
    names: tuple[str, ...]   # more names it can be chosen by
    hint: str                # shown if nothing is found: how to get it

    def offers(self) -> list[Offer]: ...

    def questions(self, ask, options, now, name: str) -> dict:
        """Asks what it has to know, returns the settings. options: the command line, now: the settings so far, name: what was chosen."""

    def prepare(self, ask, now) -> dict:
        """After the last question: install, log in. Returns settings that have changed."""

    def check(self, settings) -> str:
        """For the doctor: one line if all is well."""

    def resume(self, settings, session: str) -> Optional[tuple[Path, list[str]]]:
        """Folder and command that open this conversation in the terminal. None = it cannot."""


# ------------------------------------------------------------------ brain


@dataclass(frozen=True)
class Capabilities:
    """What a brain can do. Be honest: the server relies on it for safety."""
    sessions: bool = False   # remembers a conversation by itself; otherwise the server sends `history` along
    tools: bool = False      # can act (files, shell, home automation), not only talk
    web: bool = False        # can look something up on the web
    isolated: bool = False   # cannot reach the owner's files, accounts, network or memory; required for children
    follow_ups: bool = False   # takes more messages while it works, see FollowUps; otherwise they wait for the end of the answer
    forks: bool = False      # understands Turn.fork, so that two answers can be worked on at the same time


class FollowUps:
    """What the user says while the brain is still at work on the question before. A brain with Capabilities.follow_ups finds one
    in its Turn (None = not wanted). It calls `open(send)` as soon as it can take more and `close()` when it cannot any
    more. The server then calls send(text) from another thread; OSError means that it did not get through."""

    def __init__(self):
        self._lock = threading.Lock()
        self._send: Optional[Callable[[str], None]] = None
        self._decided = threading.Event()
        self.opened = False   # ever, for kiste.check

    def open(self, send: Callable[[str], None]) -> None:
        with self._lock:
            self._send, self.opened = send, True
        self._decided.set()

    def close(self) -> None:
        with self._lock:
            self._send = None
        self._decided.set()

    def wait(self) -> None:
        """Until the brain has opened or closed it: starting it takes a moment."""
        self._decided.wait()

    def offer(self, text: str) -> bool:
        """False = too late, it has to be asked as a question of its own."""
        with self._lock:
            if self._send is None:
                return False
            try:
                self._send(text)
            except (OSError, ValueError):   # ValueError: the pipe is closed already
                return False
            return True


@dataclass(frozen=True)
class Turn:
    """One question to a brain."""
    text: str
    instructions: str = ""                         # system prompt: how to talk, what is allowed
    session: Optional[str] = None                  # from an earlier Done, None = new conversation
    title: str = ""                                # human-readable name for a new conversation
    history: tuple[tuple[str, str], ...] = ()      # (question, answer) pairs, only for brains without sessions
    follow_ups: Optional[FollowUps] = None         # only for brains with Capabilities.follow_ups
    fork: bool = False                             # go on in a copy of the session, which stays as it is (Capabilities.forks)


@dataclass(frozen=True)
class Say:
    """Text for the user. It is spoken at once, so yield it as soon as a sentence or paragraph is complete."""
    text: str


@dataclass(frozen=True)
class Working:
    """The brain uses a tool. Nothing is spoken."""
    tool: str = ""


@dataclass(frozen=True)
class Done:
    """The last event of a successful turn."""
    session: Optional[str] = None                  # pass it to the next Turn to go on with this conversation


Event = Union[Say, Working, Done]


class BrainError(RuntimeError):
    """A turn failed. `kind` decides what the user hears, the message goes only to the log and to job.json.

    limit         quota or rate limit reached
    timeout       took too long; the adapter has stopped the work
    session_lost  the session no longer exists; the server asks again in a new conversation
    failed        everything else
    """
    KINDS = ("limit", "timeout", "session_lost", "failed")

    def __init__(self, kind: str, message: str = ""):
        assert kind in self.KINDS, kind
        super().__init__(message)
        self.kind = kind


@runtime_checkable
class Brain(Protocol):
    capabilities: Capabilities

    def ask(self, turn: Turn) -> Iterator[Event]:
        """Answer one question as a generator: any number of Say and Working, then one Done; or raise BrainError.

        The server closes the generator early when it can no longer use the answer. Stop everything you started then
        (processes, containers, requests): put the clean-up in `finally`."""

    # Optional:
    #   read(turn) -> Iterator[Event]      like ask, but without any tool, file or memory: for texts of strangers, who must
    #                                      not get anything done. Only needed if the brain has tools or the web
    #   quick(instructions, text) -> Iterator[Event]   like read, for a short text somebody waits for: think as little as possible.
    #                                      text() returns the text and how many seconds there are for it, but only when the text
    #                                      is known. Start before that whatever takes time. It raises if there is none after all
    #   ready() -> bool                    False = not set up (a token is missing ...); the profile is switched off
    #   usage(refresh: bool) -> dict       quotas for the display, shape: see usage_shape() below


def usage_shape(provider: str, name: str, source: str, limits: list[dict] = (), updated: Optional[float] = None,
                age_s: Optional[int] = None, error: Optional[str] = None) -> dict:
    """What GET /api/box/usage returns. Each limit: {"id", "label", "used": 0..1 or None, "resets_at": Unix time or
    None, "window_s": length of the period or None, "status": "allowed" | "rejected"}. Not a period but money, credits or
    whatever a vendor counts: add "value", shown large instead of the percentage ("$191"), and "of" ("of $300"), both
    short. The box shows the first two and knows no vendors."""
    return {"provider": provider, "name": name, "source": source, "updated": int(updated) if updated else None,
            "age_s": age_s, "limits": list(limits), "error": error if not limits else None}


# ------------------------------------------------------------------ ears and mouth


@runtime_checkable
class SpeechToText(Protocol):
    def transcribe(self, audio: Path, language: str) -> str:
        """The words in a recording (any format ffmpeg reads), "" if there are none. `language` is a code like "de".
        The box records up to 10 minutes. If your model takes less, cut with kiste.audio.pieces()."""

    # Optional: load() -> None


@runtime_checkable
class TextToSpeech(Protocol):
    def speak(self, text: str) -> bytes:
        """The text as a complete WAV file (16-bit, mono). The text is already prepared for speaking: no Markdown,
        numbers as words if the language does that, pronunciation list applied."""

    # Optional: load() -> None


@dataclass
class Adapter:
    """What the registry knows about a loaded adapter."""
    kind: str
    name: str
    path: Path
    instance: object = field(repr=False)


# ------------------------------------------------------------------ language


@runtime_checkable
class Language(Protocol):
    """A language is a module with these names: kiste/lang/<code>/__init__.py, or your own in
    extensions/<code>/language.py. Copy kiste/lang/en and translate; `name` is how the owner is called."""

    CODE: str                      # "de", handed to the speech recognition
    PRONUNCIATION: Path            # list of words the voice says wrong, see lexicon.py

    # Said by the server itself, without a brain
    FAILED: str
    LIMIT: str                     # the brain's quota is used up
    TIMEOUT: str
    NOT_UNDERSTOOD: str
    NEW_CONVERSATION: str
    FINISHED: str                  # the brain worked, but wrote nothing
    PASSED_ON: str                 # said something while the brain works: it has been told
    # ENTER, a pattern, may be missing: "Enter" as the last word of a dictation. The group `about` matches if it is only spoken about
    # DICTATE_TO, a pattern, may be missing: the computer named right behind DICTATE, in the group `to`
    DICTATE_ABSENT: str            # {name}, the computer that was named or chosen, cannot take it
    DICTATE_INSERTED: str          # dictated to the box: it stands where the cursor is on a computer
    DICTATE_KEPT: str              # nobody could insert it, it is in the list
    DICTATE_EMPTY: str             # "Dictate", and nothing behind it
    # May be missing, for what was said about a text that stands there: DICTATE_CHANGED, DICTATE_DELETED, DICTATE_UNCHANGED (it did not work)
    UNKNOWN_VOICE: str
    TOO_SHORT: str
    NO_VOICE_LEARNED: str          # the voice check is on, but there is no profile yet
    # Learning the voice of the owner, see lesson.py. {sentence} is the next one to repeat
    LEARN_VOICE_EXAMPLE: str       # what to say for it
    LESSON_START: str
    LESSON_SENTENCES: list         # five, each about three seconds long, with many different sounds and no digits
    LESSON_NEXT: str
    LESSON_AGAIN: str              # it was another sentence, or too short
    LESSON_CANCEL: object          # compiled pattern, looked for in short messages
    LESSON_CANCELLED: str
    LESSON_OVER: str               # it was too long ago
    LESSON_FAILED: str             # the sentences do not sound like one person
    LESSON_DONE: str
    LESSON_DONE_CHECK_OFF: str     # learned, but the settings keep the check off
    KIDS_ON: str                   # switched by voice
    KIDS_OFF: str
    KIDS_IS_ON: str                # only asked
    KIDS_IS_OFF: str
    KIDS_NEEDS_VOICE: str          # the voice check is off, so nobody could be told apart
    KIDS_NOT_READY: str            # its brain has no login
    KIDS_FAILED: str
    KIDS_LIMIT: str
    KIDS_NOT_UNDERSTOOD: str

    # Shown, not said
    CONVERSATION_TITLE: str        # with {now}, a datetime
    CUT_OFF: str                   # marks an answer in the diary that broke off
    NO_QUOTA: str
    QUOTA_LABELS: dict             # five_hour, seven_day, seven_day_opus, seven_day_sonnet, spend

    SOMEONE: str                   # what to call the owner if owner.name is not set
    NEW_PHRASE: object             # compiled pattern: start of a message that asks for a new conversation
    COMMANDS: dict                 # name: (patterns that all have to be found, pattern that must not), see commands.py
    MISHEARD_NAME: object          # compiled pattern: what the speech recognition makes of "Kiste" at the start; group 1 stays
    UNVERIFIED: str                # note for the brain: voice not checked
    KIDS_PROMPT: str

    TALK_ONLY: str                 # added to both prompts if the brain has neither tools nor web: do not make things up

    def owner_prompt(self, name: str, tools: bool) -> str: ...   # tools: say so before you look something up
    def about_the_kiste(self, name: str, root: Path) -> str: ...   # where its code and guides are, for agents
    def diary_hint(self, name: str, folder: Path) -> str: ...
    def late_note(self, name: str, when, today) -> str: ...
    def late_questions(self, name: str, questions, today) -> str: ...   # [(when, text)], asked offline, for one answer
    def missed_recordings(self, times, today) -> str: ...       # spoken: these could not be understood
    def recordings_arrived(self, count: int, minutes: int) -> str: ...   # spoken: at least two, the answer will take about so long
    def interrupted_note(self, name: str, missed: str) -> str: ...
    def follow_up_note(self, name: str) -> str: ...             # the message after it comes while the brain works
    def with_history(self, history, text: str) -> str: ...      # for brains that take one text only
    def money(self, amount: float, currency: str) -> str: ...   # short, for the display: "$191"
    def of_limit(self, limit: str) -> str: ...                  # "of $300"
    def goes_on(self, before: str, after: str) -> bool: ...     # the full stop at the end of `before` is no end
    def numbers_to_words(self, text: str) -> str: ...           # return `text` if the voice reads digits well


def missing_in_language(module) -> list[str]:
    methods = [k for k, v in vars(Language).items() if callable(v) and not k.startswith("_")]
    return [name for name in [*Language.__annotations__, *methods] if not hasattr(module, name)]
