"""kiste phone: ask with the iPhone, without a box. Shows a code for its camera, which opens a page of your server with two shortcuts and
the connection to paste into them.

iOS only takes signed shortcuts. They are included. Only if you have changed them they are signed here, which needs a Mac.
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import sys
import time
import urllib.parse
from datetime import datetime, timezone
from pathlib import Path

import segno

from .client import Client
from .settings import ROOT, Settings
from .setup import address
from .terminal import Stop, busy, fancy, say, show, speak, system_language, talking, wrong

NAMES = ("Kiste", "Kiste Text")
READY = ROOT / "shortcut/ready"
SIGNED = b"AEA1"   # how a signed file begins


def source(name: str) -> str:
    """What a signed file was made from stands next to it, so that a new version is signed again."""
    return hashlib.sha256((READY / f"{name}-unsigned.shortcut").read_bytes()).hexdigest()


def signed(data: Path, name: str) -> Path | None:
    """Only what is meant for everybody: these files never hold an address or a token."""
    if name not in NAMES:
        return None
    for file in (READY / f"{name}.shortcut", data / "phone" / f"{name}.shortcut"):
        made_from = file.with_suffix(".sha256")
        if file.exists() and file.read_bytes()[:4] == SIGNED and made_from.exists() and made_from.read_text().strip() == source(name):
            return file
    return None


def possible(data: Path) -> bool:
    return all(signed(data, n) for n in NAMES) or bool(shutil.which("shortcuts"))


def sign(data: Path) -> None:
    missing = [n for n in NAMES if not signed(data, n)]
    if not missing:
        return
    if not shutil.which("shortcuts"):
        raise Stop("These shortcuts are not signed yet, and only a Mac can do that. Run  kiste phone  on a Mac once and copy its folder data/phone here")
    (data / "phone").mkdir(parents=True, exist_ok=True)
    for name in missing:
        file = data / "phone" / f"{name}.shortcut"
        file.unlink(missing_ok=True)   # an old one must not count as the new one
        with busy(f"Signing {name}"):
            r = subprocess.run(["shortcuts", "sign", "--mode", "anyone", "--input", str(READY / f"{name}-unsigned.shortcut"),
                                "--output", str(file)], capture_output=True, text=True)
        file.with_suffix(".sha256").write_text(source(name) + "\n")
        if not signed(data, name):
            raise Stop(f"The Mac could not sign the shortcut. It needs the internet, and often an Apple account that is logged in.\n{r.stderr.strip()[-400:]}")


def picture(url: str) -> str:
    """Black on white whatever the colours of the terminal are, two rows in one line."""
    rows = [list(r) for r in segno.make(url, error="l", micro=False).matrix_iter(border=3)]
    rows += [[0] * len(rows[0])] * (len(rows) % 2)
    ink = {0: 231, 1: 16}
    return "\n".join("  " + "".join(f"\x1b[38;5;{ink[int(a > 0)]};48;5;{ink[int(b > 0)]}m▀" for a, b in zip(top, low)) + "\x1b[0m"
                     for top, low in zip(rows[::2], rows[1::2]))


def first_question(client: Client, since: str, seconds: float = 900) -> dict | None:
    """The first finished one that a phone has asked since then."""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            for job in json.loads(client.get(f"/api/jobs?since={urllib.parse.quote(since)}")):
                if str(job.get("source", "")).startswith("iphone") and job.get("done"):
                    return job
        except (OSError, ValueError):
            pass
        time.sleep(2)
    return None


def main(args: list[str]) -> int:
    from .usb import needs_server
    settings = Settings(os.environ, root=ROOT)
    speak(settings.str("language") or system_language())
    try:
        needs_server(settings)
        say("iPhone")
        sign(settings.data)
        url = f"{address(settings.int('port', 10041))}/phone"
        code = f"{url}#{settings.str('token')}"
        if fancy():
            print(f"{picture(code)}\n")
        show(f"Point the camera of the iPhone at the code, in the same Wi-Fi. Or open this there:\n{code}\n"
              "It holds your token, so only show it to people who may ask your server. The page explains every tap.")
        if not sys.stdout.isatty():
            return 0
        since = datetime.now(timezone.utc).isoformat(timespec="seconds")
        with busy("Waiting for a question. Ctrl-C ends this"):
            job = first_question(Client(settings), since)
        if job and job.get("answer"):
            with talking(job.get("transcript") or "", job["answer"]):
                pass
            show("Your iPhone is set up.")
        elif job:
            show(f"The question arrived, but: {job.get('error') or 'no answer'}. What is wrong: kiste doctor")
        return 0
    except KeyboardInterrupt:
        print()
        return 0
    except Stop as e:
        wrong(e)
    return 1
