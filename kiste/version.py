"""kiste version: which one is in this folder, and which one the running server is."""
from __future__ import annotations

import os
import subprocess
import tomllib
from pathlib import Path

from .settings import ROOT


def here(root: Path = ROOT) -> str:
    """The number, and the commit if it came from Git: between two releases only that says which one it is."""
    try:
        number = tomllib.loads((root / "pyproject.toml").read_text())["project"]["version"]
    except (OSError, ValueError, KeyError):
        number = "unknown"
    if not (root / ".git").exists():
        return number
    try:
        said = [subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True, timeout=10, check=True).stdout.strip()
                for args in (("log", "-1", "--format=%h, %cs"), ("status", "--porcelain", "--untracked-files=no"))]
    except (OSError, subprocess.SubprocessError):
        return number
    return f"{number} ({said[0]}{', changed' if said[1] else ''})"


def both(running: str | None, root: Path = ROOT) -> str:
    """running: what the server says about itself, None if it does not say or does not run."""
    mine = here(root)
    return mine if running in (None, mine) else f"{mine}, but the server still runs {running}: kiste restart"


def main(_args: list[str]) -> int:
    from .client import Client
    from .settings import Settings
    print(f"Kiste {both(Client(Settings(os.environ)).version())}")
    return 0
