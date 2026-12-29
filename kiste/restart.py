"""Restart the running server as soon as nobody waits for an answer:

    uv run python -m kiste restart        or: kiste restart

Made for agents that change the server while they are talking through it: a direct restart would cut off their own answer.
First the server is put together here from the new code and settings, as at a start. If that fails, the error is shown and
the running server goes on as it is. Only changes in .env need a real restart, the process keeps its environment.
"""
from __future__ import annotations

import logging
import os
import sys
import time
import traceback
from pathlib import Path

from .settings import WINDOWS, Settings

log = logging.getLogger("kiste")

IDLE_S = 20   # so long after the last question: the box still has to fetch the end of the answer


def flag(settings: Settings) -> Path:
    return settings.data / "restart"


def watch(server) -> None:
    """Runs in the server. The new program takes the place of the old one, whoever has started it does not notice."""
    wanted = flag(server.settings)
    while True:
        time.sleep(1)
        if wanted.exists() and server.pipeline.idle_s() >= IDLE_S:
            wanted.unlink(missing_ok=True)   # first of all, otherwise it would restart forever
            log.info("restarting, as asked for by kiste.restart")
            if WINDOWS:   # whoever has started it does it again, see windows.py and serve.py
                from .windows import RESTART
                logging.shutdown()
                os._exit(RESTART)
            os.execve(sys.executable, sys.orig_argv, server.settings.env)


def main(_args: list[str] | None = None) -> int:
    from .api import create_app
    from .server import Server
    try:
        settings = Settings(os.environ)
        create_app(Server(settings))
    except Exception:
        traceback.print_exc()
        print("NOT OK: this version would not start. The running server goes on as it is.")
        return 1
    settings.data.mkdir(parents=True, exist_ok=True)
    flag(settings).touch()
    print(f"ok: the server restarts once nobody has asked anything for {IDLE_S} seconds, a moment later it is back")
    return 0


if __name__ == "__main__":
    sys.exit(main())
