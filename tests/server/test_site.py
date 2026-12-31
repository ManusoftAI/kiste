"""The website (site/build.py) and the designs of the app (client/designs.py): what they make out of the texts and the designs of the box."""
import json
import re
import runpy
import sys

import pytest

from conftest import ROOT


def build(monkeypatch, to):
    monkeypatch.setattr(sys, "argv", ["build.py", str(to)])
    runpy.run_path(str(ROOT / "site/build.py"))


def test_the_website(tmp_path, monkeypatch):
    to = tmp_path / "site"
    build(monkeypatch, to)
    for code, page in (("en", to / "index.html"), ("de", to / "de/index.html")):
        html = page.read_text(encoding="utf-8")
        assert f'lang="{code}"' in html and "{{" not in html and html.count("aria-current=page") == 1
        # Every picture, script and page of ours is there, from this folder
        for link in re.findall(r'(?:src|href|poster)="([^"#:]+)"', html):
            assert (page.parent / link).exists(), f"{page}: {link}"
        screens = re.search(r'data-screens="([^"]+)"', html)[1]   # the beginning of every name
        data = json.loads(re.search(r'<script[^>]*id="data"[^>]*>(.*?)</script>', html, re.S)[1])
        for design in data:
            for state in ("home", "listen", "think", "speak", "done"):
                assert (page.parent / f"{screens}{design}-{state}.webp").exists(), f"{code} {design} {state}"
    build(monkeypatch, to)   # what it made itself it makes again
    assert (to / "index.html").exists()


def test_it_never_writes_over_something_else(tmp_path, monkeypatch):
    (tmp_path / "diary.txt").write_text("mine")
    with pytest.raises(SystemExit, match="not empty"):
        build(monkeypatch, tmp_path)
    assert (tmp_path / "diary.txt").read_text() == "mine"


def test_the_designs_of_the_app():
    made = runpy.run_path(str(ROOT / "client/designs.py"))
    assert made["script"]() == (ROOT / "client/desktop/ui/designs.js").read_text(encoding="utf-8"), "run: python3 client/designs.py"
    for d in (made["design"](n) for n in ("sunset", "terminal", "paper")):
        assert set(d["looks"]) == {"ask", "dictation", "meeting", "kids"} and all(re.fullmatch(r"#[0-9a-f]{6}|transparent", c) for c in d["colors"].values())
