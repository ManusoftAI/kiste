"""kiste app: gets the app for this Mac, or its newest version, and connects it with this server. Talk to it and dictate into any program,
without the box. On a Mac without a server: install/app.sh
"""
from __future__ import annotations

import json
import os
import subprocess
import sys
from pathlib import Path

from .settings import ROOT, Settings
from .setup import write

ID = "io.github.manusoftai.kiste"


def notes() -> Path:
    return Path.home() / "Library/Application Support" / ID


def installed() -> bool:
    """By install/app.sh. One that somebody has built is not touched."""
    return sys.platform == "darwin" and (notes() / "installed").exists()


def get(*args: str) -> int:
    return subprocess.run(["bash", str(ROOT / "install/app.sh"), *args]).returncode


def connect(s: Settings) -> None:
    """The app reads this when it starts, and deletes it: client/desktop/src/settings.rs. Not as an argument, others could see the token."""
    notes().mkdir(parents=True, exist_ok=True)
    write(notes() / "connect.json", json.dumps({"name": "", "place": s.str("place") or "other", "link": {
        "url": f"http://127.0.0.1:{s.int('port', 10041)}", "token": s.str("token")}}), 0o600)


def main(_args: list[str]) -> int:
    if sys.platform != "darwin":
        print("So far the app is only for the Mac. On a Mac without a server:\n\n"
              "curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install/app.sh | bash\n\nThe connection for it: kiste phone")
        return 1
    connect(Settings(os.environ))
    if code := get():
        return code
    print("Hold Control and Space, and talk. With Option and Space it writes where the cursor is.\n"
          "macOS asks for the microphone, and with the first dictation for Accessibility: allow both.")
    return 0
