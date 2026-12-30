"""Tries out an adapter or a language without the server, for people who write their own:

    uv run --env-file .env python -m kiste.check brain my-llm ["a question"]
    uv run python -m kiste.check stt whisper recording.wav
    uv run python -m kiste.check tts piper ["a sentence"]        writes check.wav
    uv run python -m kiste.check language fr
    uv run --env-file .env python -m kiste.check target nano     a program to dictate into, see docs/targets.md; each test is one request

Uses config/kiste.toml like the server. Asking a brain costs one real question.
"""
from __future__ import annotations

import io
import sys
import time
import traceback
import wave
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime
from pathlib import Path

from . import registry
from .contracts import BrainError, Capabilities, Done, FollowUps, Say, Turn, Working
from .dictation import Place
from .settings import Settings
from .targets import LAYERS, Targets, Wrong
from .targets import read as read_target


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


def target(name: str, settings: Settings) -> None:
    """Reads extensions/targets/<name>.toml or the built-in one, shows what it means, and tries its tests with the brain that corrects."""
    there = Targets(settings.extensions / "targets")
    expect(name in there.files(), f"there is no target {name!r}, there are: {', '.join(there.files())}")
    one = read_target(there.files()[name])
    print(one.path)
    for system in ("mac", "windows"):
        known = name in LAYERS or name in [t["id"] for t in there.for_app(system)]
        r = there.resolve(name, system)
        print(f"{system}: " + (f"programs {', '.join(r['programs']) or 'all'}; title {' or '.join(r['title']) or 'any'}; {r['behavior'] or 'nothing special'}"
                               if known else "never used, no program is named for it"))
    print(there.writing(name, "")[0] or "no instructions for the model")
    if not one.tests:
        return print("no tests")
    from .server import Server   # late: it loads the ears and the voice
    server = Server(settings)
    expect(server.dictation.quick, "nobody corrects dictations, see [dictation] in config.example/kiste.toml")

    def attempt(test: dict) -> tuple[dict, str, str]:
        place = Place(test.get("marked", ""), test.get("before", ""), bool(test.get("before")), name)
        return test, *server.dictation.correct(test["say"], lambda: place, 20)
    wrong = 0
    with ThreadPoolExecutor(3) as pool:
        for test, text, change in pool.map(attempt, one.tests):
            told = {k: [test[k]] if isinstance(test.get(k), str) else test.get(k, []) for k in ("expect", "never")}
            fine = all(t in text for t in told["expect"]) and not any(t in text for t in told["never"]) and test.get("change", change) == change
            wrong += not fine
            print(f"{'ok    ' if fine else 'NOT OK'} {test['say']!r} -> {change or 'text'} {text!r}")
    expect(not wrong, f"{wrong} of {len(one.tests)} tests")


def main(args: list[str]) -> int:
    kinds = {"brain": brain, "stt": stt, "tts": tts}
    if len(args) < 2 or args[0] not in (*kinds, "language", "target"):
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
        elif args[0] == "target":
            target(args[1], settings)
        else:
            adapter = registry.load(args[0], args[1], settings)
            if args[0] == "brain":
                registry.setup_of(args[1], settings)   # has the right shape, or there is none
            print(adapter.path)
            kinds[args[0]](adapter.instance, lang, name, *args[2:3])
    except (Broken, BrainError, Wrong) as e:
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
