"""kiste connect: lets something ask this server: the app on another computer, an iPhone, a box. It asks what, and shows what that needs.

    kiste connect app      the app on another computer
    kiste connect here     the app on this computer, the same as: kiste app
    kiste connect phone    an iPhone, the same as: kiste phone
    kiste connect box      a box with a USB cable, the same as: kiste box
    kiste connect wifi     a box without a cable, on its setup page
"""
from __future__ import annotations

import argparse
import os
import re
import sys

from . import app
from .settings import ROOT, WINDOWS, Settings
from .setup import address, number, reachable
from .terminal import Ask, Stop, paint, say, show, speak, system_language, tr, wrong

LINE = re.compile(r"\s*(https?://[^/#\s]+)(?:/[^#\s]*)?(?:#|\s+)([!-~]+)\s*")


def line(where: str, token: str) -> str:
    """Address and token in one piece, the same for everything. client/core/src/link.rs and the setup page of the box take it apart."""
    return f"{where}#{token}"


def parts(text: str) -> tuple[str, str] | None:
    """Also as the page for the iPhone writes it: http://server:10041/phone#token, or with a space."""
    m = LINE.fullmatch(text)
    return (m[1], m[2]) if m else None


def show_line(settings: Settings) -> None:
    port, token = settings.int("port", 10041), settings.str("token")
    print(f"\n{paint(line(address(port), token), 'orange')}\n")   # nothing in front of it, so that it can be copied
    if (ip := number(port)) and ip != address(port):
        show("If the server is not found by its name, take this one:")
        print(f"\n{line(ip, token)}\n")
    show("It holds your token, so only give it to people who may ask your server.")


def for_app(settings: Settings) -> None:
    say("The app on another computer")
    show("1. Get the app there. On Windows load this and start it:")
    print(f"\n{app.SETUP}\n")
    show("On a Mac, in the Terminal:")
    print(f"\n{app.FOR_MAC}\n")
    show('2. In the app choose "I have one", or later Settings, Server, "Add a server", and paste this line as the connection:')
    show_line(settings)


def for_box(settings: Settings) -> None:
    say("A box without a cable")
    show("On the box: tap Settings, then Setup, the entry with the pencil. Open that page on a phone or computer, add a server there,\n"
         "and paste this line as its address:")
    show_line(settings)


def main(args: list[str]) -> int:
    p = argparse.ArgumentParser(prog="kiste connect", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("what", nargs="?", choices=["app", "here", "phone", "box", "wifi"])
    what = p.parse_args(args).what
    settings, ask = Settings(os.environ, root=ROOT), Ask(False)
    speak(settings.str("language") or system_language())
    try:
        if not settings.str("token"):
            raise Stop("This server is not set up yet: kiste setup")
        what = what or ask.choice("What do you want to connect?", [
            ("app", "The app on another computer", "Mac or Windows"),
            *([("here", "The app on this computer")] if WINDOWS or sys.platform == "darwin" else []),
            ("phone", "An iPhone"),
            ("box", "A box with a USB cable", "also puts the program on a new one"),
            ("wifi", "A box without a cable", "on its setup page")], "app")
        if what == "here":
            return app.main([])
        if what != "box":   # there the cable comes first, and kiste box looks itself
            reachable(ask, settings.int("port", 10041))
        if what in ("phone", "box"):
            from . import phone, usb
            return (phone if what == "phone" else usb).main([])
        (for_app if what == "app" else for_box)(settings)
        return 0
    except Stop as e:
        wrong(e)
    except EOFError:
        wrong("This asks questions, so it needs a terminal")
    except KeyboardInterrupt:
        print()
    return 1
