"""Tries out an adapter or a language without the server, for people who write their own:

    uv run --env-file .env python -m kiste.check brain my-llm ["a question"]
    uv run python -m kiste.check stt whisper recording.wav
    uv run python -m kiste.check tts piper ["a sentence"]        writes check.wav
    uv run python -m kiste.check language fr

Uses config/kiste.toml like the server. Asking a brain costs one real question.
"""
from __future__ import annotations

import io
import sys
import time
import traceback
import wave
from datetime import datetime
from pathlib import Path

from . import registry
from .contracts import BrainError, Capabilities, Done, FollowUps, Say, Turn, Working
from .settings import Settings


class Broken(Exception):
    """The adapter does not keep to contracts.py."""


def expect(ok, message: str) -> None:
    if not ok:
        raise Broken(message)


def brain(it, lang, name: str, question: str = "") -> None:
    expect(isinstance(it.capabilities, Capabilities), "capabilities is not a Capabilities(...)")
    print(it.capabilities)
    expect(it.ready() if hasattr(it, "ready") else True, "ready() says no: a token or program is missing")
    start, last, said = time.monotonic(), None, 0
    c = it.capabilities
    turn = Turn(question or "What is two plus two?", instructions=lang.owner_prompt(name, c.tools), title="kiste.check",
                follow_ups=FollowUps() if c.follow_ups else None)
    for last in (events := it.ask(turn)):
        expect(isinstance(last, (Say, Working, Done)), f"ask() yields {last!r}, expected Say, Working or Done")
        print(f"{time.monotonic() - start:6.1f} s  {last}")
        said += isinstance(last, Say)
        if isinstance(last, Done):
            break
    expect(isinstance(last, Done), "ask() ended without Done; raise BrainError if it failed")
    expect(next(events, None) is None, "ask() goes on after Done")
    expect(said, "no Say: nothing would be heard")
    expect(bool(last.session) == c.sessions, "Done.session and Capabilities.sessions do not fit together")
    expect(not c.follow_ups or turn.follow_ups.opened, "Capabilities.follow_ups, but turn.follow_ups was never opened")
    if c.forks and c.sessions:
        *_, copy = it.ask(Turn("And three times three?", instructions=turn.instructions, session=last.session, fork=True))
        expect(isinstance(copy, Done) and copy.session and copy.session != last.session, "Capabilities.forks, but turn.fork made no new session")
    if hasattr(it, "usage"):
        usage = it.usage(False)
        expect({"provider", "name", "limits"} <= set(usage), "usage() has another shape, see usage_shape()")
        print("quota:", usage["limits"] or usage.get("error"))


def stt(it, lang, _name: str, file: str = "") -> None:
    expect(Path(file).is_file(), "give a recording: python -m kiste.check stt <name> <file>")
    if hasattr(it, "load"):
        it.load()
    start = time.monotonic()
    text = it.transcribe(Path(file), lang.CODE)
    expect(isinstance(text, str), f"transcribe() returned {type(text).__name__}, expected str")
    print(f"{time.monotonic() - start:.1f} s: {text!r}")


def tts(it, lang, _name: str, text: str = "") -> None:
    if hasattr(it, "load"):
        it.load()
    start = time.monotonic()
    data = it.speak(text or lang.TOO_SHORT)
    took = time.monotonic() - start
    try:
        with wave.open(io.BytesIO(data)) as w:
            shape, secs = (w.getsampwidth(), w.getnchannels()), w.getnframes() / w.getframerate()
    except Exception as e:
        raise Broken(f"speak() did not return a WAV file: {e}")
    expect(shape == (2, 1), "the WAV file has to be 16-bit and mono")
    expect(secs > 0, "the WAV file is empty")
    Path("check.wav").write_bytes(data)
    print(f"{secs:.1f} s of speech in {took:.1f} s -> check.wav")
    if took > secs:
        print("slower than speaking: there will be pauses in long answers")


def language(it, name: str) -> None:
    now = datetime.now()
    for text in (it.owner_prompt(name, True), it.about_the_kiste(name, Path("kiste")), it.diary_hint(name, Path("diary")), it.late_note(name, now, now),
                 it.interrupted_note(name, "…"), it.with_history([("a", "b")], "c"), it.money(12.5, "USD"),
                 it.of_limit("$300"), it.numbers_to_words("At 7:30 it is 21.5 degrees, 3 of 12."),
                 it.CONVERSATION_TITLE.format(now=now)):
        expect(isinstance(text, str) and text, "one of the functions returned no text")
    expect(it.PRONUNCIATION.is_file(), f"{it.PRONUNCIATION} is missing")
    expect(hasattr(it.NEW_PHRASE, "match"), "NEW_PHRASE has to be a compiled pattern")
    print(it.numbers_to_words("At 7:30 it is 21.5 degrees, 3 of 12."))


def main(args: list[str]) -> int:
    kinds = {"brain": brain, "stt": stt, "tts": tts}
    if len(args) < 2 or args[0] not in (*kinds, "language"):
        print(__doc__)
        return 2
    settings = Settings.from_environment()
    if args[0] == "language":
        settings.env["KISTE_LANGUAGE"] = args[1]
    lang = registry.language(settings)
    name = settings.str("owner.name") or lang.SOMEONE
    try:
        if args[0] == "language":
            language(lang, name)
        else:
            adapter = registry.load(args[0], args[1], settings)
            if args[0] == "brain":
                registry.setup_of(args[1], settings)   # has the right shape, or there is none
            print(adapter.path)
            kinds[args[0]](adapter.instance, lang, name, *args[2:3])
    except (Broken, BrainError) as e:
        print(f"NOT OK: {f'{e.kind}: ' if isinstance(e, BrainError) else ''}{e}")
        return 1
    except Exception as e:   # where it happened helps whoever writes the adapter
        traceback.print_exc()
        print(f"NOT OK: {type(e).__name__}: {e}")
        return 1
    print("ok")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
