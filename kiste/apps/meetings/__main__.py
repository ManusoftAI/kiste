"""What the brain may do with a meeting while talking about it:

    python -m kiste.apps.meetings list
    python -m kiste.apps.meetings name <id> <number of the speaker> <name>
    python -m kiste.apps.meetings title <id> <title>
    python -m kiste.apps.meetings filed <id> <where>
    python -m kiste.apps.meetings delete <id>
"""
from __future__ import annotations

import os
import sys

from kiste.settings import ROOT, Settings, read_env

from .store import Store


def main(args: list[str]) -> int:
    settings = Settings({**read_env(ROOT / ".env"), **os.environ})
    store = Store(settings.data / "meetings")
    if args == ["list"]:
        for m in store.overview():
            print(m["id"], m["state"], m.get("title", ""), sep="\t")
        return 0
    wanted = {"name": 4, "title": 3, "filed": 3, "delete": 2}
    if not args or wanted.get(args[0]) != len(args):
        print(__doc__.strip(), file=sys.stderr)
        return 2
    d = store.find(args[1])
    if not d:
        print(f"no meeting {args[1]}", file=sys.stderr)
        return 1
    try:
        if args[0] == "name":
            store.name(d, int(args[2]), args[3])
        elif args[0] == "title":
            store.note(d, title=args[2].strip()[:60])
        elif args[0] == "filed":
            store.note(d, filed=args[2].strip()[:60])
        else:
            store.delete(d)
    except ValueError as e:
        print(e, file=sys.stderr)
        return 1
    print("deleted for good. Its empty folder stays for a while as a note for the box" if args[0] == "delete" else "ok")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
