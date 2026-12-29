"""kiste app: gets the app for this Mac or Windows computer, or its newest version, and connects it with this server. Talk to it and dictate into
any program, without the box. On a computer without a server: install/app.sh, on Windows kiste-setup.exe
"""
from __future__ import annotations

import hashlib
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from .settings import ROOT, WINDOWS, Settings
from .setup import write
from .terminal import show, speak, system_language

ID = "io.github.manusoftai.kiste"
SETUP = "https://github.com/ManusoftAI/kiste/releases/latest/download/kiste-setup.exe"   # from .github/workflows/app.yml


def notes() -> Path:
    if WINDOWS:
        return Path(os.environ["APPDATA"]) / ID
    return Path.home() / "Library/Application Support" / ID


def installed() -> bool:
    """By install/app.sh. One that somebody has built is not touched."""
    if WINDOWS:
        import winreg
        try:
            winreg.CloseKey(winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Microsoft\Windows\CurrentVersion\Uninstall\Kiste"))
            return True
        except OSError:
            return False
    return sys.platform == "darwin" and (notes() / "installed").exists()


def is_open() -> bool:
    """Only for Windows, install/app.sh looks itself."""
    r = subprocess.run(["tasklist", "/FI", "IMAGENAME eq kiste-desktop.exe", "/NH"], capture_output=True)
    return b"kiste-desktop.exe" in r.stdout


def get_setup(quiet: bool) -> int:
    """The same as install/app.sh for Windows. Never closes the app: it may be recording a meeting."""
    with tempfile.TemporaryDirectory() as d:
        file, note = Path(d, "kiste-setup.exe"), notes() / "installed"
        if subprocess.run(["curl", "-fsSL", "--retry", "2", f"{SETUP}.sha256", "-o", f"{d}/sum"], stderr=subprocess.DEVNULL).returncode:
            if quiet:   # `kiste update`: there is internet, so this version has none
                return 0
            show("There is no app to download. No internet, or this version has none yet")
            return 1
        wanted = Path(d, "sum").read_text(encoding="ascii", errors="replace").split()[:1]
        if installed() and note.exists() and [note.read_text()] == wanted:
            if not quiet:
                show("The app is up to date, it is in the start menu")
            return 0
        if is_open():
            show("There is a newer app. Quit the one that is open through its symbol beside the clock, then: kiste app")
            return 0 if quiet else 1
        show("Getting the app")
        if subprocess.run(["curl", "-fsSL", "--retry", "2", SETUP, "-o", str(file)]).returncode:
            show("The download broke off, please try again")
            return 1
        if [hashlib.sha256(file.read_bytes()).hexdigest()] != wanted:
            show("The download is damaged, please try again")
            return 1
        if code := subprocess.run([str(file), *(["/S"] if quiet else [])]).returncode:
            return code
        notes().mkdir(parents=True, exist_ok=True)
        note.write_text(wanted[0])
        return 0


def get(*args: str) -> int:
    if WINDOWS:
        return get_setup("--quiet" in args)
    return subprocess.run(["bash", str(ROOT / "install/app.sh"), *args]).returncode


def connect(s: Settings) -> None:
    """The app reads this when it starts, and deletes it: client/desktop/src/settings.rs. Not as an argument, others could see the token."""
    notes().mkdir(parents=True, exist_ok=True)
    write(notes() / "connect.json", json.dumps({"name": "", "place": s.str("place") or "other", "link": {
        "url": f"http://127.0.0.1:{s.int('port', 10041)}", "token": s.str("token")}}), 0o600)


def main(_args: list[str]) -> int:
    if not WINDOWS and sys.platform != "darwin":
        print("So far the app is only for the Mac and Windows. For Windows: " + SETUP + "\nOn a Mac without a server:\n\n"
              "curl -fsSL https://raw.githubusercontent.com/ManusoftAI/kiste/main/install/app.sh | bash\n\nThe connection for it: kiste phone")
        return 1
    s = Settings(os.environ)
    speak(s.str("language") or system_language())
    connect(s)
    if code := get():
        return code
    if WINDOWS:
        show("Hold Ctrl, Alt and K, and talk. With Ctrl, Alt and D it writes where the cursor is.")
        return 0
    show("Hold Control and Space, and talk. With Option and Space it writes where the cursor is.\n"
          "macOS asks for the microphone, and with the first dictation for Accessibility: allow both.")
    return 0
