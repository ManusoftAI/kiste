"""kiste connect: what the app, an iPhone and a box need to ask this server."""
import re

import pytest

from conftest import ROOT
from kiste import app, connect, phone, usb
from kiste.settings import Settings


@pytest.fixture
def here(monkeypatch, tmp_path):
    """A server on Linux, called server.local."""
    monkeypatch.setattr(connect, "Settings", lambda *_, **__: Settings({"KISTE_TOKEN": "tok", "KISTE_LANGUAGE": "en"}, root=tmp_path))
    monkeypatch.setattr(connect, "address", lambda port: f"http://server.local:{port}")
    monkeypatch.setattr(connect, "number", lambda port: f"http://10.0.0.5:{port}")
    monkeypatch.setattr(connect, "reachable", lambda *_: None)
    monkeypatch.setattr(connect, "WINDOWS", False)
    monkeypatch.setattr(connect.sys, "platform", "linux")
    return monkeypatch


def test_one_line_for_everything():
    for text in (connect.line("http://a:1", "t_1-2"), "http://a:1/phone#t_1-2", " http://a:1 t_1-2\n", "http://a:1/#t_1-2"):
        assert connect.parts(text) == ("http://a:1", "t_1-2"), text
    for text in ("", "http://a:1", "http://a:1#", "a:1#t", "ftp://a#t", "http://#t", "http://a b c"):
        assert connect.parts(text) is None, text


@pytest.mark.parametrize("what", ["app", "wifi"])
def test_shows_the_line_alone_so_that_it_can_be_copied(here, capsys, what):
    assert connect.main([what]) == 0
    lines = capsys.readouterr().out.splitlines()
    assert "http://server.local:10041#tok" in lines and "http://10.0.0.5:10041#tok" in lines   # not every network finds a name
    assert (app.SETUP in lines and app.FOR_MAC in lines) == (what == "app")


def test_asks_what_and_leaves_the_rest_to_the_command_for_it(here, capsys):
    ran = []
    for module in (phone, usb, app):
        here.setattr(module, "main", lambda args, name=module.__name__: ran.append(name) or 0)
    for reply in "23":
        here.setattr("builtins.input", lambda _, reply=reply: reply)
        assert connect.main([]) == 0
    assert ran == ["kiste.phone", "kiste.usb"] and "this computer" not in capsys.readouterr().out   # there is no app for Linux
    here.setattr(connect.sys, "platform", "darwin")
    here.setattr("builtins.input", lambda _: "2")
    assert connect.main([]) == 0 and ran[-1] == "kiste.app"


def test_without_a_token_or_a_terminal_it_says_why(here, capsys, tmp_path):
    here.setattr("builtins.input", lambda _: (_ for _ in ()).throw(EOFError()))
    assert connect.main([]) == 1 and "terminal" in capsys.readouterr().err
    here.setattr(connect, "Settings", lambda *_, **__: Settings({"KISTE_LANGUAGE": "en"}, root=tmp_path))
    assert connect.main(["app"]) == 1 and "kiste setup" in capsys.readouterr().err


def test_nobody_is_sent_to_the_iphone_for_the_app():
    """`kiste phone` was the only one that showed the connection, also for a Windows computer."""
    texts = (ROOT / "client/desktop/ui/texts.js").read_text(encoding="utf-8")
    assert "kiste phone" not in texts and texts.count("kiste connect") == 2
    computer, *phones = re.split(r"^## (?=The iPhone|iPhone|Android)", (ROOT / "client/README.md").read_text(encoding="utf-8"), flags=re.M)
    assert phones and "kiste phone" not in computer   # for the apps of the phones it is the right one
    german = (ROOT / "kiste/lang/de/setup.py").read_text(encoding="utf-8")
    for button in ("installHave", "add"):   # what the terminal tells people to click is what they see
        en, de = re.findall(rf'\b{button}: "([^"]+)"', texts)
        assert f'"{en}"' in (ROOT / "kiste/connect.py").read_text(encoding="utf-8") and f"„{de}“" in german
