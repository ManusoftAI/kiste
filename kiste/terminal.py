"""How the commands look in a terminal, and how they ask.

The look comes from the box: the orange dot of its logo, the bar of its start screen, its display with the answer. In a pipe,
in a log, with NO_COLOR or without UTF-8 it is plain text, and the answers are numbers.
"""
from __future__ import annotations

import getpass
import glob
import importlib
import os
import re
import select
import shutil
import sys
import textwrap
import threading
import time
from contextlib import contextmanager
from functools import cache

if os.name == "nt":
    import msvcrt
else:
    import termios
    import tty

STYLES = {"bold": "1", "dim": "2", "red": "31", "green": "32", "orange": "38;5;202"}
WAVE = "▁▂▄▆█▆▄▂"


class Stop(Exception):
    """Cannot go on, the text says why."""


# ------------------------------------------------------------------ language

_texts: list[tuple[re.Pattern, str]] = []


def system_language() -> str:
    if os.name == "nt":
        import ctypes
        return {7: "de"}.get(ctypes.windll.kernel32.GetUserDefaultUILanguage() & 0x3ff, "en")
    return next((v[:2] for k in ("LC_ALL", "LC_MESSAGES", "LANG") if (v := os.environ.get(k))), "en")


def speak(code: str) -> None:
    """From now on in this language, as far as there is a kiste/lang/<code>/setup.py for it."""
    try:
        texts = importlib.import_module(f"{__package__}.lang.{code}.setup").TEXTS
    except ImportError:
        texts = {}
    # The one with the most words first: "{} is missing" would also fit to others
    _texts[:] = [(re.compile(re.escape(english).replace(r"\{\}", "(.+?)"), re.S), german)
                 for english, german in sorted(texts.items(), key=lambda x: -len(x[0].replace("{}", "")))]


def tr(text: object) -> str:
    text = str(text)
    for english, there in _texts:
        if m := english.fullmatch(text):
            first, *rest = there.split("{}")
            return first + "".join(part + more for part, more in zip(m.groups(), rest))
    return text


def show(text: str) -> None:
    print(tr(text), flush=True)


def wrong(why: object) -> None:
    print(f"\n{paint(tr('ERROR:'), 'red')} {tr(why)}", file=sys.stderr)


# ------------------------------------------------------------------ look

@cache
def _colours() -> bool:
    if os.name != "nt":
        return True
    from .windows import colours
    return colours()


def fancy() -> bool:
    return (sys.stdout.isatty() and os.environ.get("TERM", "xterm" if os.name == "nt" else "dumb") != "dumb" and _colours() and "NO_COLOR" not in os.environ
            and (sys.stdout.encoding or "").lower().replace("-", "") == "utf8")


def paint(text: str, *styles: str) -> str:
    if not fancy():
        return text
    codes = [STYLES[s] for s in styles]
    if os.environ.get("COLORTERM") in ("truecolor", "24bit"):   # the Terminal of a Mac only has 256 colours
        codes = ["38;2;255;90;54" if c == STYLES["orange"] else c for c in codes]
    return f"\x1b[{';'.join(codes)}m{text}\x1b[0m"


def width() -> int:
    return min(shutil.get_terminal_size().columns, 88)


def mark(ok: bool) -> str:
    return paint("✓" if ok else "✗", "green" if ok else "red") if fancy() else "ok" if ok else "!!"


def say(text: str) -> None:
    """The next part begins."""
    text = tr(text)
    line = f"  {paint('──', 'dim')} {paint(text, 'bold')} {paint('─' * max(2, width() - len(text) - 8), 'dim')}"
    print(f"\n{line if fancy() else f'== {text}'}", flush=True)


def bar(seconds: float) -> str:
    """The one of the start screen: a bright piece runs from left to right."""
    at = int(seconds * 14) % 26
    return "".join(paint("━", "orange" if at - 6 < i <= at else "dim") for i in range(20))


@contextmanager
def moving(frame, up: int = 0):
    """Draws frame(seconds) again and again while the block runs, `up` lines above the cursor."""
    over, start = threading.Event(), time.monotonic()
    there, back = (f"\x1b[{up}A", f"\x1b[{up}B") if up else ("", "")

    def draw() -> None:
        while not over.wait(0.08):
            print(f"{there}\r{frame(time.monotonic() - start)}{back}\r", end="", flush=True)

    thread = threading.Thread(target=draw, daemon=True)
    thread.start()
    try:
        yield
    finally:
        over.set()
        thread.join()


@contextmanager
def busy(text: str):
    """Shows that it is still alive, for everything that says nothing itself."""
    text = tr(text)
    if not fancy():
        print(text, flush=True)
        yield
        return
    text = textwrap.shorten(text, max(10, width() - 34), placeholder=" …")
    try:
        with moving(lambda t: f"  {bar(t)}  {text} {paint(f'{t:.0f} s', 'dim')}\x1b[K"):
            yield
    finally:
        print("\r\x1b[K", end="", flush=True)


@contextmanager
def talking(question: str, answer: str):
    """The box with both on its display. While the block runs it moves like when it talks."""
    question, answer = tr(question), tr(answer)
    if not fancy():
        print(answer, flush=True)
        yield
        return
    room = min(46, width() - 10)

    def row(text: str = "", style: str = "dim", right: str = "││") -> str:
        return f"  {paint('││', 'dim')} {paint(text.ljust(room), style)} {paint(right, 'dim')}"

    def wave(t: float) -> str:
        return row("".join(WAVE[(i + int(t * 12)) % len(WAVE)] for i in range(24)).center(room), "orange")

    lines = [row(), *(row(x) for x in textwrap.wrap(question, room)), row(right="│▐"),   # the button
             *(row(x, "bold", "│▐" if i == 0 else "││") for i, x in enumerate(textwrap.wrap(answer, room, max_lines=6, placeholder=" …"))),
             row(), wave(0)]
    edge = "─" * room
    print("\n".join(["", paint(f"  ╭──{edge}──╮", "dim"), paint(f"  │╭─{edge}─╮│", "dim"), *lines,
                     paint(f"  │╰─{edge}─╯│", "dim"), paint(f"  ╰──{edge}──╯", "dim")]), flush=True)
    with moving(wave, up=3):
        yield


# ------------------------------------------------------------------ questions

def _keys() -> bool:
    return fancy() and sys.stdin.isatty()


def _title(question: str) -> None:
    first, sign, more = question.partition("? ")
    head = textwrap.wrap(first + sign.strip(), width() - 6)
    print(f"\n  {paint('●', 'orange')} " + "\n    ".join(paint(x, "bold") for x in head))
    for line in textwrap.wrap(more, width() - 6):
        print(f"    {paint(line, 'dim')}")


@contextmanager
def _each_key(fd: int):
    """Every key counts at once, not only after Enter."""
    if os.name == "nt":   # there it depends on how it is read
        yield
        return
    before = termios.tcgetattr(fd)
    try:
        tty.setcbreak(fd)
        yield
    finally:
        termios.tcsetattr(fd, termios.TCSADRAIN, before)


def _windows_key() -> str:
    key = msvcrt.getwch()
    if key in ("\x00", "\xe0"):   # an arrow or the like, what it is comes next
        return {"H": "\x1b[A", "P": "\x1b[B"}.get(msvcrt.getwch(), "")
    if key == "\x03":
        raise KeyboardInterrupt
    if key == "\x1a":
        raise EOFError
    return key


def _key(fd: int) -> str:
    """One key. An arrow is three bytes."""
    if os.name == "nt":
        return _windows_key()
    key = os.read(fd, 1)
    if not key:
        raise EOFError
    while key[:1] == b"\x1b" and len(key) < 3 and select.select([fd], [], [], 0.05)[0]:
        key += os.read(fd, 1)
    return key.decode(errors="ignore")


def _folders(start: str, n: int) -> str | None:
    found = sorted(glob.glob(glob.escape(os.path.expanduser(start)) + "*/"))
    return found[n] if n < len(found) else None


def _line(folder: bool) -> str:
    """A line that can be edited: arrow up brings back what was typed before, Tab completes folders."""
    if os.name == "nt":   # the window itself can do that, only without completing folders
        return input("    > ")
    import readline   # not at the top: it already changes input() for those who only want to see a colour
    readline.set_completer_delims("")
    readline.set_completer(_folders if folder else lambda *_: None)
    readline.parse_and_bind("bind ^I rl_complete" if "libedit" in (readline.__doc__ or "") else "tab: complete")
    return input("    > ")   # no colour in here, the editing would count it as text


class Ask:
    """Questions in the terminal. With --yes every answer is the suggestion."""

    def __init__(self, yes: bool):
        self.yes = yes

    def text(self, question: str, default: str = "", check=None, given: str | None = None, folder: bool = False) -> str:
        """`given` comes from the command line, then nobody is asked. About `check` see _right."""
        question = tr(question)

        def read(again: bool) -> str:
            if not _keys():
                return input(f"\n{question}{f' [{default}]' if default else ''}: ").strip() or default
            if not again:
                _title(question)
                if default:
                    print(f"    {paint(f'Enter = {default}', 'dim')}")
            return _line(folder).strip() or default
        return self._right(read, default, check, given)

    def secret(self, question: str, check=None) -> str:
        question = tr(question)
        return self._right(lambda _: getpass.getpass(f"\n{f'  ● {question}' if _keys() else question}: ").strip(), "", check, None)

    def _right(self, read, default: str, check, given: str | None) -> str:
        """Asks until the answer can work. `check` sees it right away and not only after the last question: it returns what is meant
        and a doubt ("" = none), or raises Stop with what is wrong."""
        alone, again = self.yes or given is not None, False
        while True:
            answer = read(again) if not alone else default if given is None else given
            try:
                value, doubt = check(answer) if check else (answer, "")
            except Stop as e:
                if alone:
                    raise
                print(f"    {mark(False)} {tr(e)}  {paint(tr('(arrow up to correct it)'), 'dim')}" if _keys() else tr(e))
                again = True
                continue
            if doubt and alone:
                show(doubt)
            elif doubt and value != default and not self.on(f"{tr(doubt)} {tr('Take it anyway?')}", False):
                again = False
                continue
            return value

    def choice(self, question: str, options: list[tuple], default):
        """`options` are (value, label) or (value, label, more about it). Returns the value."""
        if self.yes:
            return default
        question, options = tr(question), [(value, *map(tr, shown)) for value, *shown in options]
        if _keys():
            return self._pick(question, options, default, {})
        print(f"\n{question}")
        for n, (_, label, *more) in enumerate(options, 1):
            print(f"  {n}  {label}{f' ({more[0]})' if more else ''}")
        start = next((n for n, o in enumerate(options, 1) if o[0] == default), 1)
        while True:
            answer = input(f"{tr('Number')} [{start}]: ").strip() or str(start)
            if answer.isdecimal() and 1 <= int(answer) <= len(options):
                return options[int(answer) - 1][0]

    def on(self, question: str, default: bool = True) -> bool:
        if self.yes:
            return default
        question = tr(question)
        if _keys():
            return self._pick(question, [(True, tr("Yes")), (False, tr("No"))], default, {"y": 0, "j": 0, "n": 1})
        while True:
            answer = input(f"\n{question} [{'Y/n' if default else 'y/N'}]: ").strip().lower()
            if answer[:1] in ("", "y", "n", "j"):
                return default if not answer else answer[0] in "yj"

    def _pick(self, question: str, options: list[tuple], default, letters: dict[str, int]):
        """With the arrow keys, a number or a letter."""
        _title(question)
        fd, count, room = sys.stdin.fileno(), len(options), shutil.get_terminal_size().columns - 7
        at = next((i for i, o in enumerate(options) if o[0] == default), 0)

        def draw() -> None:
            for i, (_, label, *more) in enumerate(options):   # a line that wraps would be in the way when drawing again
                label = label[:room]
                about = paint(more[0][:max(0, room - len(label) - 2)], "dim") if more else ""
                print(f"\r\x1b[K    {paint(f'❯ {label}', 'orange', 'bold') if i == at else f'  {label}'}  {about}")

        try:
            with _each_key(fd):
                print("\x1b[?25l", end="")   # no cursor
                draw()
                while (key := _key(fd)) not in ("\r", "\n"):
                    if key.lower() in letters:
                        at = letters[key.lower()]
                        break
                    if key in ("\x1b[A", "\x1bOA"):
                        at = (at - 1) % count
                    elif key in ("\x1b[B", "\x1bOB"):
                        at = (at + 1) % count
                    elif key.isdecimal() and 1 <= int(key) <= count:
                        at = int(key) - 1
                    print(f"\x1b[{count}A", end="")
                    draw()
        finally:
            print("\x1b[?25h", end="", flush=True)
        print(f"\x1b[{count}A\x1b[J    > {options[at][1]}", flush=True)
        return options[at][0]
