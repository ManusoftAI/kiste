"""Looks for your own data in a firmware before others get it: python3 install/find_secrets.py <folder of the server> <file>...

Searched for: every value in .env and config/box.env, everything in box/wireguard-box.conf, and config/private-words.txt."""
import re
import sys
from pathlib import Path

HARMLESS = {"en", "de", "on", "off", "true", "false", "Home"}


def own(root: Path) -> dict[str, bytes]:
    """What must not be in there, by the place it comes from."""
    out = {}
    for name, pattern in ((".env", r"^(?:export )?(\w+)=(.*)$"), ("config/box.env", r"^(?:export )?(\w+)=(.*)$"),
                          ("box/wireguard-box.conf", r"^(\w+) *= *(.*)$")):
        file = root / name
        for key, value in re.findall(pattern, file.read_text() if file.exists() else "", re.M):
            value = value.strip().strip("\"'")
            if len(value) > 3 and value not in HARMLESS and not value.startswith("0.0.0.0/"):
                out[f"{name}: {key}"] = value.encode()
    return out


def found(root: Path, files: list[Path]) -> list[str]:
    words = root / "config/private-words.txt"
    patterns = [re.compile(w.encode(), re.I) for w in (words.read_text().splitlines() if words.exists() else []) if w.strip()]
    bad = []
    for file in files:
        data = file.read_bytes()
        bad += [f"{file.name}: {place}" for place, value in own(root).items() if value in data]
        bad += [f"{file.name}: {m[0]!r}" for p in patterns if (m := p.search(data))]
    return bad


if __name__ == "__main__":
    bad = found(Path(sys.argv[1]), [Path(p) for p in sys.argv[2:]])
    print("\n".join(["Your own data is in the firmware, do not publish it:", *bad]) if bad else "Nothing of yours is in there")
    sys.exit(bool(bad))
