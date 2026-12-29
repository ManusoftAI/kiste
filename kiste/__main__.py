"""The command `kiste`, on the computer of the server:

    kiste setup        ask everything and set it up; again to change an answer
    kiste connect      connect a box, the app on another computer, or an iPhone: it asks which, and shows what that needs
    kiste ask "..."    ask a question here, without anything else
    kiste box          put the firmware on a new box and set it up, over USB
    kiste app          the app for this computer: talk, and dictate into any program
    kiste phone        ask with the iPhone
    kiste doctor       find out what is wrong
    kiste logs         what the server is doing right now
    kiste update       get the newest version, for the box as well
    kiste version      which version this is
    kiste restart      restart the server as soon as nobody is waiting for an answer
    kiste do           let the box do something, for the agent that answers it
    kiste check        try an adapter or a language you have written
    kiste serve        run the server in this window
    kiste uninstall    stop it and remove it from the autostart

Without the command: `uv run python -m kiste ...` in this folder. More about one of them: kiste <command> --help
"""
from __future__ import annotations

import importlib
import os
import subprocess
import sys
from pathlib import Path

from .service import certificates
from .settings import ROOT, WINDOWS, read_env

GIT = Path(os.environ.get("LOCALAPPDATA", "")) / "Kiste/git/cmd"   # install.ps1 puts it there if there is none
COMMANDS = {"setup": "setup", "connect": "connect", "ask": "client", "box": "usb", "phone": "phone", "app": "app", "doctor": "doctor", "logs": "service", "update": "update", "version": "version",
            "restart": "restart", "check": "check", "do": "do", "serve": "serve", "uninstall": "service"}


def main() -> int:
    name, args = (sys.argv[1:2] or [""])[0], sys.argv[2:]
    name = "version" if name in ("--version", "-V") else name
    if name not in COMMANDS:
        print(__doc__.strip())
        return 0 if name in ("", "help", "-h", "--help") else 2
    os.chdir(ROOT)
    if WINDOWS:
        if not sys.flags.utf8_mode:   # files, pipes and other programs: otherwise everything has the letters of the country
            return subprocess.run([sys.executable, "-X", "utf8", "-m", "kiste", *sys.argv[1:]], env={**os.environ, "PYTHONUTF8": "1"}).returncode
        os.environ["PATH"] += os.pathsep + str(GIT)
    for key, value in (certificates() | read_env(ROOT / ".env")).items():
        os.environ.setdefault(key, value)
    module = importlib.import_module(f".{COMMANDS[name]}", __package__)
    if args[:1] in (["--help"], ["-h"]) and name != "setup":
        print((module.__doc__ or "").strip())
        return 0
    try:
        return getattr(module, name if COMMANDS[name] == "service" else "main")(args) or 0
    except KeyboardInterrupt:
        print()
        return 130


if __name__ == "__main__":
    sys.exit(main())
