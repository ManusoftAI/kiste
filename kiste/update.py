"""kiste update: gets the newest version. The server restarts when nobody is waiting for an answer, the box updates itself after
that. Your settings stay, and so does what you have changed in the code, if it is committed on a branch of your own.
"""
from __future__ import annotations

import os
import shlex
import subprocess
import sys

from . import app, usb, version
from .service import autostart
from .settings import ROOT, WINDOWS

REPO = "https://github.com/ManusoftAI/kiste"   # the same as in install.sh


def git(*args: str) -> str:
    r = subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(r.stderr.strip() or r.stdout.strip())
    return r.stdout.strip()


def move() -> str:
    """The commands that turn an unpacked folder into one from Git. The old one stays, nothing is deleted."""
    old = next(p for n in range(1, 100) if not (p := ROOT.with_name(f"{ROOT.name}-old{n if n > 1 else ''}")).exists())
    keep = [n for n in (".env", "config", "extensions", "data", "models") if (ROOT / n).exists()]
    if WINDOWS:
        from .windows import quoted
        return "\n".join(["kiste uninstall", f"Move-Item {quoted(ROOT)} {quoted(old)}", f"git clone {quoted(os.environ.get('KISTE_REPO') or REPO)} {quoted(ROOT)}",
                          *(f"Copy-Item -Recurse -Force {quoted(old / n)} {quoted(ROOT)}" for n in keep), f"cd {quoted(ROOT)}; .\\install.ps1"])
    here, there = shlex.quote(str(ROOT)), shlex.quote(str(old))
    return "\n".join([
        "kiste uninstall", f"mv {here} {there}", f"git clone {shlex.quote(os.environ.get('KISTE_REPO') or REPO)} {here}",
        *([f"cp -Rp {' '.join(shlex.quote(str(old / n)) for n in keep)} {here}/"] if keep else []),
        f"cd {here} && ./install.sh"])


def main(_args: list[str]) -> int:
    if not (ROOT / ".git").exists():
        print(f"This is Kiste {version.here(ROOT)}. It did not come from Git, so it cannot update itself. These commands change that once and for all,\n"
              f"with your settings, conversations and models. The old folder stays until you delete it:\n\n{move()}")
        return 1
    if WINDOWS and "KISTE_KEPT" in os.environ:   # it would end itself half way
        print("The server has to stop for this on Windows, and you run inside of it. Somebody has to type it in a window: kiste update")
        return 1
    try:
        if changed := git("status", "--porcelain", "--untracked-files=no"):
            print(f"There are changes that are not committed. Keep them on a branch of your own first (git switch -c own, git commit -a):\n{changed}")
            return 1
        before = git("rev-parse", "HEAD")
        git("fetch", "-q", "origin")
        if git("branch", "--show-current") == "main":
            git("merge", "-q", "--ff-only", "origin/main")
        else:
            try:
                git("rebase", "-q", "origin/main")
            except RuntimeError as e:
                git("rebase", "--abort")
                print(f"Your own changes and the new version do not fit together, nothing was changed. Do it by hand: git rebase origin/main\n{e}")
                return 1
    except RuntimeError as e:
        print(f"That did not work: {e}", file=sys.stderr)
        return 1
    print(git("log", "--oneline", "--no-decorate", f"{before}..HEAD") or "There is nothing new.")
    print(f"This is Kiste {version.here(ROOT)}")
    unfinished = ROOT / git("rev-parse", "--git-path", "kiste-update")   # the next call goes on if something breaks off here
    if git("rev-parse", "HEAD") != before:
        unfinished.touch()
    if unfinished.exists():
        kept = autostart() if WINDOWS else None   # a program that runs cannot be replaced there
        if kept and (kept := kept if kept.running() else None):
            kept.stop()
        try:
            if subprocess.run(["uv", "sync", "--frozen", "--no-dev"], cwd=ROOT).returncode:
                return 1
        finally:
            if kept:
                kept.start()
        # A process of its own, so that it already is the new code which is tried out
        if code := subprocess.run([sys.executable, "-m", "kiste", "restart"], cwd=ROOT).returncode:
            return code
        unfinished.unlink()
    if app.installed():
        app.get("--quiet")   # if that does not work, the old one still does
    try:
        usb.newest(ROOT / "box/dist")   # the box loads it when nobody is using it
    except usb.Stop as e:
        print(e)
        return 1
    return 0
