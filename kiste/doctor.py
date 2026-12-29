"""kiste doctor: looks at every part and says what is wrong and what to do about it. Changes nothing."""
from __future__ import annotations

import json
import os
import shutil
import socket
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Callable, Iterator
from urllib.parse import urlparse

from . import registry, service, version
from .client import Client
from .settings import BRAIN, ROOT, WINDOWS, Settings
from .terminal import Stop, mark


class Wrong(Exception):
    """The text says what to do."""


def look_at_version(s: Settings) -> str:
    return version.both(Client(s).version(), ROOT)


def look_at_settings(s: Settings) -> str:
    from .server import Server
    if not s.file.exists():
        raise Wrong(f"there is no {s.file}: kiste setup")
    Server(s)   # raises with an explanation if something does not fit together
    if unknown := s.unknown():
        raise Wrong(f"nobody knows these settings, typing mistakes? {', '.join(unknown)}")
    return str(s.file)


def look_at_token(s: Settings) -> str:
    if not s.str("token"):
        raise Wrong("KISTE_TOKEN is missing in .env, so every request is refused: kiste setup")
    env = ROOT / ".env"
    if not WINDOWS and env.exists() and env.stat().st_mode & 0o077:
        raise Wrong("others on this computer can read .env: chmod 600 .env")
    return "is set"


def look_at_brain(s: Settings) -> str:
    name = s.str("brain", BRAIN)
    try:
        setup = registry.setup_of(name, s)
        return setup.check(s) if setup else name
    except Stop as e:
        raise Wrong(str(e)) from None


def look_at_voice(s: Settings) -> str:
    piper = s.path("piper.voice", ROOT / "models/piper/en_US-lessac-medium.onnx")
    if not piper.exists():
        raise Wrong(f"{piper} is missing: kiste setup")
    tts = s.str("tts", "piper")
    if tts == "pocket":
        url = urlparse(s.str("pocket.url", "http://127.0.0.1:10042"))
        try:
            socket.create_connection((url.hostname, url.port or 80), 3).close()
        except OSError:
            raise Wrong("Pocket TTS does not answer, so the small voice speaks. After a start it needs a minute. If it stays like this: kiste setup") from None
    if s.str("speaker.check", "off") == "on":
        import speaker
        if not speaker.PROFILE.exists():
            raise Wrong("the voice check is on, but knows no voice, so everybody is refused. Say to the Kiste: Learn my voice")
    return tts


def look_at_server(s: Settings) -> str:
    if not Client(s).healthy():
        raise Wrong("it does not answer. See why: kiste logs, or run it in this window: kiste serve")
    if not Client(s).accepted():
        raise Wrong("another server with another token answers here. Stop that one, then: kiste setup")
    if not service.autostart().installed():
        return "runs, but does not start with the computer: kiste setup"
    return "runs, starts with the computer"


def look_at_limits(s: Settings) -> str:
    if not Client(s).healthy():
        return "unknown, the server does not run"
    usage = json.loads(Client(s).get("/api/box/usage"))
    if full := [x["label"] for x in usage.get("limits") or [] if (x.get("used") or 0) >= 1]:
        raise Wrong(f"used up: {', '.join(full)}")
    return ", ".join(f"{x['label']} {x['used']:.0%}" for x in usage.get("limits") or [] if x.get("used") is not None) or "none known"


def look_at_box(s: Settings) -> str:
    seen = s.data / "box.json"
    if not seen.exists():
        return "none has reported yet. Set one up: kiste box, or on the box under Settings, Setup"
    box = json.loads(seen.read_text())
    ago = datetime.now(timezone.utc) - datetime.fromisoformat(box["seen"])
    text = f"version {box['version']} at {box['ip']}, last seen {int(ago.total_seconds() // 60)} min ago"
    if box.get("reset") in ("panic", "int_wdt", "task_wdt", "wdt"):
        raise Wrong(f"{text}. It crashed ({box['reset']}), the reason is in data/box-log")
    newest = s.path("firmware_dir", ROOT / "box/dist") / "manifest.json"
    if newest.exists() and (new := json.loads(newest.read_text())["version"]) != box["version"]:
        text += f". It gets {new} when nobody is using it"
    return text


def look_at_room(_s: Settings) -> str:
    free = shutil.disk_usage(ROOT).free / 2**30
    if free < 2:
        raise Wrong(f"only {free:.1f} GB free")
    return f"{free:.0f} GB free"


CHECKS: dict[str, Callable[[Settings], str]] = {
    "Version": look_at_version, "Settings": look_at_settings, "Token": look_at_token, "Language model": look_at_brain, "Voice": look_at_voice,
    "Server": look_at_server, "Limits": look_at_limits, "Box": look_at_box, "Disk": look_at_room}


def results(s: Settings) -> Iterator[tuple[str, bool, str]]:
    for name, check in CHECKS.items():
        try:
            yield name, True, check(s)
        except Wrong as e:
            yield name, False, str(e)
        except Exception as e:   # a broken part must not hide the others
            yield name, False, f"{type(e).__name__}: {e}"


def main(_args: list[str]) -> int:
    bad = 0
    try:
        settings = Settings(os.environ)
    except ValueError as e:
        print(f"{mark(False)}  Settings: {e}")
        return 1
    for name, ok, text in results(settings):
        bad += not ok
        print(f"{mark(ok)}  {name}: {text}", flush=True)
    print("\nEverything is fine." if not bad else f"\n{bad} thing{'s' if bad > 1 else ''} to do. The log of the server: kiste logs")
    return 1 if bad else 0
