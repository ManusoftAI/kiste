"""kiste serve: runs the server in this window until you press Ctrl+C, and the program for the voice with it.

With --alone only the server. The autostart uses that, because there the voice is a service of its own.
"""
from __future__ import annotations

import os
import socket
import subprocess
import sys
from contextlib import contextmanager
from pathlib import Path

from . import service
from .settings import ROOT, WINDOWS, Settings


def taken(port: int) -> bool:
    with socket.socket() as s:
        s.settimeout(1)
        return s.connect_ex(("127.0.0.1", port)) == 0


@contextmanager
def voice(settings: Settings):
    """Runs next to the server, unless it does so already."""
    cmd, started = service.programs(settings).get("pocket-tts"), None
    if cmd and not Path(cmd[0]).exists():
        print("The natural voice is missing: kiste setup. Until then the simple one speaks.")
    elif cmd and not taken(int(cmd[cmd.index("--port") + 1])):
        started = subprocess.Popen(cmd, cwd=ROOT, env={**os.environ, **service.environment(settings)},
                                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        print("The voice is starting. The first time it loads its model, until then the simple one speaks.")
    try:
        yield started
    finally:
        if started:
            started.terminate()
            started.wait()


def main(args: list[str]) -> int:
    import uvicorn
    settings = Settings(os.environ)

    def run() -> None:   # a graceful stop would otherwise wait for the box, which always has a call open
        uvicorn.run("app:app", host="0.0.0.0", port=settings.int("port", 10041), timeout_graceful_shutdown=5)
    if "--alone" in args:
        run()
    else:
        with voice(settings):
            if not WINDOWS:
                run()
                return 0
            from .windows import RESTART   # there the server cannot replace itself, see restart.py
            while (code := subprocess.run([sys.executable, "-m", "kiste", "serve", "--alone"], cwd=ROOT).returncode) == RESTART:
                pass
            return code
    return 0
