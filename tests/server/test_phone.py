"""kiste phone: the page for the iPhone, its shortcuts and the code for the camera."""
import json
import plistlib
import re
import shutil
import subprocess
import sys

import pytest
import segno
from fastapi.testclient import TestClient

from conftest import ROOT
from kiste import phone
from kiste.api import create_app
from kiste.settings import Settings
from kiste.terminal import Stop


@pytest.fixture
def ready(monkeypatch, tmp_path):
    folder = tmp_path / "ready"
    folder.mkdir()
    for name in phone.NAMES:
        (folder / f"{name}-unsigned.shortcut").write_bytes(b"bplist00")
    monkeypatch.setattr(phone, "READY", folder)
    return folder


def test_page_and_shortcuts_need_no_token_and_give_nothing_away(w, ready):
    w.server.token = "very-secret"
    web = TestClient(create_app(w.server))
    page = web.get("/phone")
    assert page.status_code == 200 and "text/html" in page.headers["content-type"] and w.server.token not in page.text
    assert web.get("/phone/Kiste.shortcut").status_code == 404   # not signed yet
    (ready / "Kiste Text.shortcut").write_bytes(b"AEA1 signed")
    (ready / "Kiste Text.sha256").write_text("of an older one")
    assert web.get("/phone/Kiste%20Text.shortcut").status_code == 404
    (ready / "Kiste Text.sha256").write_text(phone.source("Kiste Text"))
    r = web.get("/phone/Kiste%20Text.shortcut")
    assert r.content == b"AEA1 signed" and "Kiste%20Text.shortcut" in r.headers["content-disposition"]   # iOS takes the name from the file
    (ready / "secret.shortcut").write_bytes(b"AEA1")
    for name in ("secret", "Kiste-unsigned", "..%2Fsecret", "%2e%2e%2fready%2fsecret"):
        assert web.get(f"/phone/{name}.shortcut").status_code == 404, name


def test_the_page_asks_for_the_shortcuts_that_exist():
    page = (ROOT / "kiste/phone.html").read_text()
    assert tuple(re.findall(r'add\("([^"]+)"', page)) == phone.NAMES
    en, de = (set(re.findall(r"(\w+):\"", page.split(f"{x}: {{", 1)[1].split("\"}", 1)[0])) for x in ("en", "de"))
    assert en == de and len(en) > 8


@pytest.mark.parametrize("name", phone.NAMES)
def test_the_included_shortcuts_ask_and_hold_nothing(name):
    raw = (ROOT / f"shortcut/ready/{name}-unsigned.shortcut").read_bytes()
    it = plistlib.loads(raw)
    (question,) = it["WFWorkflowImportQuestions"]
    first = it["WFWorkflowActions"][question["ActionIndex"]]
    assert first["WFWorkflowActionParameters"]["WFTextActionText"] == "" == question["DefaultValue"]
    assert not re.search(rb"https?://(?!www\.apple\.com/DTDs)[\w.]|[0-9a-f]{32}", raw)


@pytest.mark.parametrize("name", phone.NAMES)
def test_the_signed_ones_are_included(name, tmp_path):
    """Without them Linux could not set up an iPhone. Changed shortcuts have to be signed again, see docs/server.md."""
    file = phone.signed(tmp_path, name)
    assert file and file.parent == phone.READY
    raw = file.read_bytes().lower()
    assert not any(word in raw for word in (b"@gmail", b"icloud.com", b"macbook", b"192.168."))


@pytest.mark.skipif(not shutil.which("cherri"), reason="needs Cherri")
def test_the_included_shortcuts_are_the_newest(tmp_path):
    subprocess.run([sys.executable, ROOT / "shortcut/build_shortcut.py", "--ask", tmp_path], check=True, capture_output=True)
    for name in phone.NAMES:
        new, old = (plistlib.loads((d / f"{name}-unsigned.shortcut").read_bytes()) for d in (tmp_path, ROOT / "shortcut/ready"))
        assert new == old, "run: python3 shortcut/build_shortcut.py --ask shortcut/ready, and sign them again"


def test_a_mac_signs_what_is_missing(ready, monkeypatch, tmp_path):
    calls = []

    def run(cmd, **_):
        calls.append(cmd)
        if works:
            open(cmd[-1], "wb").write(b"AEA1")
        return subprocess.CompletedProcess(cmd, 0, "", "no account")   # it does not always say so with its exit code
    monkeypatch.setattr(phone.subprocess, "run", run)
    monkeypatch.setattr(phone.shutil, "which", lambda _: None)
    assert not phone.possible(tmp_path)
    with pytest.raises(Stop, match="only a Mac"):
        phone.sign(tmp_path)
    monkeypatch.setattr(phone.shutil, "which", lambda x: f"/usr/bin/{x}")
    works = False
    with pytest.raises(Stop, match="no account"):
        phone.sign(tmp_path)
    works = True
    phone.sign(tmp_path)
    assert calls[-1][:4] == ["shortcuts", "sign", "--mode", "anyone"] and all(phone.signed(tmp_path, n) for n in phone.NAMES)
    n = len(calls)
    phone.sign(tmp_path)
    assert len(calls) == n and phone.possible(tmp_path)
    (ready / "Kiste-unsigned.shortcut").write_bytes(b"bplist00 new")   # after an update the old one was handed out for ever
    phone.sign(tmp_path)
    assert len(calls) == n + 1 and phone.signed(tmp_path, "Kiste")


def test_the_code_in_the_terminal_is_the_right_one():
    text = "http://my-computer.local:10041/phone#" + "ab12" * 12
    rows = []
    for line in phone.picture(text).splitlines():
        cells = re.findall(r"38;5;(\d+);48;5;(\d+)m▀", line)
        rows += [[int(c[i] == "16") for c in cells] for i in (0, 1)]
    want = [[int(x > 0) for x in r] for r in segno.make(text, error="l", micro=False).matrix_iter(border=3)]
    assert rows[:len(want)] == want and not any(map(any, rows[len(want):])) and len(rows[0]) < 70


def test_waits_for_the_question_of_a_phone(monkeypatch):
    monkeypatch.setattr(phone.time, "sleep", lambda _: None)
    box, open_, done = {"source": "box", "done": True}, {"source": "iphone", "done": False}, {"source": "iphone-text", "done": True, "answer": "Hi"}
    replies = iter([OSError("away"), [], [box, open_], [box, done]])

    class Web:
        def get(self, path):
            assert "%2B00%3A00" in path   # a bare + would be a space
            r = next(replies)
            if isinstance(r, Exception):
                raise r
            return json.dumps(r).encode()
    assert phone.first_question(Web(), "2026-01-01T00:00:00+00:00") == done


def test_without_a_terminal_it_only_shows_the_address(ready, monkeypatch, tmp_path, capsys):
    monkeypatch.setattr("kiste.usb.needs_server", lambda _: None)
    monkeypatch.setattr(phone, "sign", lambda _: None)
    monkeypatch.setattr(phone, "address", lambda port: f"http://me.local:{port}")
    monkeypatch.setattr(phone, "Settings", lambda *_, **__: Settings({"KISTE_TOKEN": "tok"}, root=tmp_path))
    assert phone.main([]) == 0 and "http://me.local:10041/phone#tok" in capsys.readouterr().out
