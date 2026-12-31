#!/usr/bin/env python3
"""The website: site/build.py [folder]  ->  index.html (English) and de/index.html. The texts are in lang/<code>.json, another language is one more
file and its pictures in screens/. imprint.<code>.html is linked if it exists; whoever publishes the site under their own name writes one."""
import json
import re
import shutil
import sys
from html import escape
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
TO = Path(sys.argv[1]) if len(sys.argv) > 1 else HERE / "_site"
LANGS = ("en", "de")


def designs() -> list:
    text = (ROOT / "client/desktop/ui/designs.js").read_text(encoding="utf-8")
    return json.loads(re.sub(r",\s*\]", "]", text[text.index("["):text.rindex("]") + 1]))


def rows(items: list, line: str) -> str:
    return "".join(line.format(*(i if isinstance(i, list) else [i])) for i in items)


def page(code: str) -> str:
    t = json.loads((HERE / f"lang/{code}.json").read_text(encoding="utf-8"))
    up = "" if code == LANGS[0] else "../"
    all_designs = designs()
    parts = {k: v for k, v in t.items() if isinstance(v, str)}
    parts |= {
        "code": code, "up": up,
        "langs": "".join(f'<a href="{up}{"" if c == LANGS[0] else c + "/"}" hreflang="{c}" lang="{c}"{" aria-current=page" if c == code else ""}>{c.upper()}</a>' for c in LANGS),
        "alternates": "".join(f'<link rel="alternate" hreflang="{c}" href="{up}{"" if c == LANGS[0] else c + "/"}">' for c in LANGS),
        "designs": "".join(f'<button type="button" data-design="{d["id"]}" aria-pressed="{str(n == 0).lower()}" style="--a:{d["colors"]["ring0"]};--b:{d["colors"]["bg"]}">{escape(d["name"].get(code) or d["name"]["en"])}</button>'
                            for n, d in enumerate(all_designs)),
        "design_data": json.dumps({d["id"]: {"colors": d["colors"], "ask": d["looks"]["ask"], "shape": d["shape"]} for d in all_designs}).replace("<", "\\u003c"),
        "says": rows(t["says"], "<li><q>{0}</q><span>{1}</span></li>"),
        "ways": rows(t["ways"], '<li><h3>{0}</h3><p>{1}</p><p class="how">{2}</p></li>'),
        "path": rows(t["path"], "<li><b>{0}</b><span>{1}</span></li>"),
        "care": rows(t["care"], "<li>{0}</li>"),
        "need": rows(t["need"], "<div><dt>{0}</dt><dd>{1}</dd></div>"),
        "more": rows(t["more"], '<li><a href="{1}">{0}</a><span>{2}</span></li>'),
        "imprint": f'<a href="{up}imprint.{code}.html">{t["imprint_name"]}</a>' if (HERE / f"imprint.{code}.html").exists() else "",
    }
    html = (HERE / "page.html").read_text(encoding="utf-8")
    return re.sub(r"\{\{(\w+)\}\}", lambda m: parts[m[1]], html)


def main() -> None:
    if (TO / ".nojekyll").exists():   # made here
        shutil.rmtree(TO)
    TO.mkdir(parents=True, exist_ok=True)
    if any(TO.iterdir()):
        sys.exit(f"{TO} is not empty")
    for code in LANGS:
        to = TO / ("index.html" if code == LANGS[0] else f"{code}/index.html")
        to.parent.mkdir(exist_ok=True)
        to.write_text(page(code), encoding="utf-8")
    for name in ("style.css", "site.js", "film.webp", *(p.name for p in HERE.glob("imprint.*.html"))):
        shutil.copy(HERE / name, TO)
    shutil.copytree(HERE / "screens", TO / "screens")
    for name in ("docs/kiste.mp4", "docs/banner.webp", "docs/photos.webp", "client/desktop/ui/montserrat.woff2", "client/desktop/icons/icon.png"):
        shutil.copy(ROOT / name, TO)
    (TO / ".nojekyll").touch()


main()
