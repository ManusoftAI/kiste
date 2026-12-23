"""kiste update: gets the newest version. The server restarts when nobody is waiting for an answer, the box updates itself after
that. Your settings stay, and so does what you have changed in the code, if it is committed on a branch of your own.
"""
from __future__ import annotations

import subprocess
import sys

from . import usb
from .settings import ROOT


def git(*args: str) -> str:
    r = subprocess.run(["git", "-C", str(ROOT), *args], capture_output=True, text=True)
    if r.returncode:
        raise RuntimeError(r.stderr.strip() or r.stdout.strip())
    return r.stdout.strip()


def main(_args: list[str]) -> int:
    if not (ROOT / ".git").exists():
        print(f"{ROOT} did not come from Git. Unpack the new version over it, then: kiste setup")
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
    unfinished = ROOT / git("rev-parse", "--git-path", "kiste-update")   # the next call goes on if something breaks off here
    if git("rev-parse", "HEAD") != before:
        unfinished.touch()
    if unfinished.exists():
        if subprocess.run(["uv", "sync", "--frozen", "--no-dev"], cwd=ROOT).returncode:
            return 1
        # A process of its own, so that it already is the new code which is tried out
        if code := subprocess.run([sys.executable, "-m", "kiste", "restart"], cwd=ROOT).returncode:
            return code
        unfinished.unlink()
    try:
        usb.newest(ROOT / "box/dist")   # the box loads it when nobody is using it
    except usb.Stop as e:
        print(e)
        return 1
    return 0
