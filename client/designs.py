#!/usr/bin/env python3
"""The designs of the box for the app: box/firmware/components/box_ui/themes/*.h -> client/desktop/ui/designs.js. Run it after changing one of them,
a test in tests/server/test_static.py compares them. The first one is what the app starts with."""
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BOX = ROOT / "box/firmware/components"
TO = ROOT / "client/desktop/ui/designs.js"
LANG = {p.stem: dict(re.findall(r'^\{"((?:[^"\\]|\\.)*)", "((?:[^"\\]|\\.)*)"\}', p.read_text(encoding="utf-8"), re.M)) for p in (BOX / "box_config/lang").glob("*.h")}


def color(s: str) -> str:
    return "#" + s.strip()[2:].lower()


def design(name: str) -> dict:
    text = re.sub(r"//.*", "", (BOX / f"box_ui/themes/{name}.h").read_text(encoding="utf-8"))
    one = lambda key, default="0x000000": (m := re.search(rf"\.{key} = (\w+)", text)) and m[1] or default
    many = lambda key: [color(c) for c in re.search(rf"\.{key} = \{{([^{{}}]*)\}}", text)[1].split(",")]
    called = re.search(r'\.name = N_\("([^"]*)"\)', text)[1]
    palette, accent = many("palette"), color(one("accent"))
    looks = re.search(r"\.look = \{(\{.*?\})\}", text)
    looks = [[color(c) for c in row.split(",")] for row in re.findall(r"\{([^{}]*)\}", looks[1])] if looks else [[c] * 4 for c in (accent, palette[3], palette[2], palette[1])]   # as look_stops() in ui_parts.c
    return {
        "id": name, "name": {"en": called, **{code: words.get(called, called) for code, words in LANG.items()}},
        "colors": {k: color(one(k)) for k in ("bg", "card", "pressed", "fg", "dim", "off", "accent", "ink", "ok", "bad", "warn")} | {"line": color(one("line")) if int(one("border", "0")) else "transparent"}
        | {f"p{i}": c for i, c in enumerate(palette)} | {f"ring{i}": c for i, c in enumerate(many("ring"))},
        "looks": dict(zip(("ask", "dictation", "meeting", "kids"), looks)), "listen": many("listen"), "speak": many("speak"),
        "border": int(one("border", "0")), "wave": one("wave").removeprefix("UI_WAVE_").lower(),
        "shape": [n for n, yes in (("square", one("round") == "false"), ("plain", one("icon_box") == "false"), ("mono", one("font") == "FONT_MONO"), ("glow", one("glow") == "true"),
                                   (one("deco").removeprefix("UI_DECO_").lower(), one("deco") != "UI_DECO_NONE")) if yes],
    }


def script() -> str:
    order = re.findall(r'#include "themes/(\w+)\.h"', (BOX / "box_ui/ui_theme.c").read_text(encoding="utf-8"))
    return "// Made by client/designs.py from the designs of the box, do not edit\nconst DESIGNS = [\n" + "".join(f"  {json.dumps(design(n), ensure_ascii=False)},\n" for n in order) + "];\n"


if __name__ == "__main__":
    TO.write_text(script(), encoding="utf-8")
    print(TO)
