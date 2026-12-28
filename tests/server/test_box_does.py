"""Commands for the box: what it may do is in the message with the answer, and only while somebody is waiting for it."""
import json
import time

import pytest

from kiste.commands import BOX, find_server, other_server, servers
from kiste.do import Wishes
from kiste.lang import de, en

KIDS = dict(who="kids")


def ask(w, text, **fields):
    w.heard = text
    return w.ask(**{"source": "box", "can": 1, **fields})


def test_every_command_has_an_answer():
    for lang in (de, en):
        assert set(lang.DO) == set(BOX) and set(BOX) <= set(lang.COMMANDS)


def test_box_gets_the_command_without_the_brain(w):
    job = ask(w, "Kiste, starte ein Meeting.")
    assert job["do"] == "meeting.start" and job["answer"] == de.DO["do_meeting"] and not w.calls


def test_recording_from_the_way_starts_nothing(w):
    job = ask(w, "Kiste, starte ein Meeting.", recorded_at=int(time.time()) - 3600)
    assert "do" not in job and job["answer"] == de.DO_LATE


def test_old_firmware_is_not_promised_anything(w):
    job = ask(w, "Öffne die Einstellungen", can=0)
    assert "do" not in job and job["answer"] == de.DO_UPDATE


@pytest.mark.parametrize("voice", [(0.05, 3.0), (0.8, 0.3)], ids=["stranger", "too short to check"])
def test_only_the_owner_starts_a_meeting(w, voice):
    assert "do" not in ask(w, "Kiste, starte ein Meeting.", voice=voice)


def test_elsewhere_the_brain_answers(w):
    job = ask(w, "Kiste, starte ein Meeting.", source="iphone")
    assert "do" not in job and len(w.calls) == 1


APP = dict(source="desktop", can=4, does="meeting.start open.dictations volume.down server nonsense")


def test_the_app_at_the_computer_names_what_it_does(w):
    assert ask(w, "Kiste, starte ein Meeting.", **APP)["do"] == "meeting.start"
    assert ask(w, "Zeig meine Diktate.", **APP)["do"] == "open.dictations" and not w.calls
    assert "do" not in ask(w, "Mach das Display heller", **APP) and len(w.calls) == 1, "it cannot, so the brain answers"


def test_dictations_need_a_newer_box(w):
    assert ask(w, "Öffne die Diktate", can=3)["answer"] == de.DO_UPDATE
    assert ask(w, "Öffne die Diktate", can=4)["do"] == "open.dictations"


# ------------------------------------------------------------------ the brain wants something

def wants(w, what, said):
    """The brain runs `kiste do` while it answers."""
    ask_brain = w.owner.brain.ask

    def ask(turn):
        said.append(w.pipeline.wishes.ask(what))
        yield from ask_brain(turn)
    w.owner.brain.ask = ask


def test_brain_lets_the_box_do_it(w):
    wants(w, "volume.down", said := [])
    job = ask(w, "Es ist mir gerade ein wenig zu laut geworden hier bei dir.")
    assert said == [None] and job["do"] == "volume.down" and job["status"] == "done"
    assert w.pipeline.wishes.ask("volume.down"), "after the answer nothing is taken any more"


def test_brain_and_the_app_at_the_computer(w):
    wants(w, "brightness.up", said := [])
    ask(w, "Es ist mir gerade ein wenig zu dunkel geworden hier bei dir.", **APP)
    wants(w, "volume.down", said)
    job = ask(w, "Es ist mir gerade ein wenig zu laut geworden hier bei dir.", **APP)
    assert "only the box" in said[0] and None in said[1:] and job["do"] == "volume.down"


@pytest.mark.parametrize("fields", [dict(source="iphone"), dict(can=0), dict(recorded_at=1), dict(about="meetings:1")],
                         ids=["phone", "old firmware", "late", "about a meeting"])
def test_brain_is_told_why_not(w, fields):
    wants(w, "meeting.start", said := [])
    if "recorded_at" in fields:
        fields = dict(recorded_at=int(time.time()) - 3600)
    job = ask(w, "Kannst du unser Gespräch jetzt bitte für mich mitschneiden, als Meeting?", **fields)
    assert "do" not in job and (said and said[0] or "about" in fields)


def test_command_line(tmp_path, monkeypatch, capsys):
    from kiste import do
    monkeypatch.setenv("KISTE_DATA", str(tmp_path))
    assert do.main(["volume.down"]) == 1 and "NOT possible" in capsys.readouterr().out
    do.Wishes(tmp_path).open({"source": "box", "can": 1}, "owner", False)
    assert do.main(["volume.down"]) == 0 and do.main(["format.card"]) == 2 and do.Wishes(tmp_path).close() == "volume.down"


def test_unchecked_voice_starts_no_meeting(tmp_path):
    from kiste.do import Wishes
    wishes = Wishes(tmp_path)
    wishes.open({"source": "box", "can": 1}, "short", False)
    assert wishes.ask("meeting.start") and wishes.ask("volume.up") is None and wishes.close() == "volume.up"


def test_several_wishes(tmp_path):
    from kiste.do import Wishes
    wishes = Wishes(tmp_path)
    wishes.open({"source": "box", "can": 2}, "owner", False)
    assert [wishes.ask(x) for x in ("brightness.down", "volume.down", "volume.down")] == [None] * 3
    assert wishes.close() == "brightness.down volume.down volume.down"
    wishes.open({"source": "box", "can": 2}, "owner", False)
    assert [bool(wishes.ask("volume.up")) for _ in range(6)] == [False] * 5 + [True]
    wishes.open({"source": "box", "can": 1}, "owner", False)   # older box
    assert wishes.ask("brightness.down") is None and "one thing" in wishes.ask("volume.down")
    assert wishes.close() == "brightness.down"


def test_two_wishes_in_one_sentence_go_to_the_brain():
    from kiste.commands import command
    from kiste.lang import en
    assert command("Mach leiser und starte ein Meeting", de) is None and command("Leiser und dunkler bitte", de) is None
    assert command("Be quieter and start a meeting", en) is None and command("Start a meeting", en) == "do_meeting"


# ------------------------------------------------------------------ "connect me to the Mac"

THERE = [dict(id=1, name="Zuhause", place="home", on=True), dict(id=2, name="MacBook", place="home", on=False),
         dict(id=5, name="Firma", place="work", on=False)]


@pytest.mark.parametrize("lang,text,name", [
    (de, "Verbinde mich mit dem Mac", "MacBook"), (de, "Kiste, verbinde dich bitte mit dem MacBook.", "MacBook"),
    (de, "Kannst du mich mit der Firma verbinden?", "Firma"), (de, "Wechsle zum Firmenserver", "Firma"), (de, "Schalte auf den Mac um", "MacBook"),
    (de, "Verbinde mich wieder mit zu Hause", "Zuhause"), (de, "Verbinde mich mit dem Büro", "Firma"), (de, "Wechsel auf den Server Zuhause", "Zuhause"),
    (en, "Connect me to the Mac please", "MacBook"), (en, "Switch to the office server", "Firma"),
    (de, "Verbinde mich mit Anna", None), (de, "Bin ich mit dem Mac verbunden?", None), (de, "Wechsle zum Thema Firma", None),
    (de, "Verbinde dich nicht mit dem Mac", None), (de, "Verbinde mich mit dem Mac und mach leiser", None), (de, "Verbinde mich mit dem Server", None),
    (de, "Wechsle zu einem neuen Thema", None), (de, "Verbinde die Lampe mit dem WLAN", None), (en, "Change the light to blue", None),
    (en, "Am I connected to the Mac?", None)])
def test_which_server(lang, text, name):
    assert (other_server(text, THERE, lang) or {}).get("name") == name


def test_two_that_fit_are_left_to_the_brain():
    two = [dict(id=i, name=n, place="work", on=False) for i, n in ((1, "Mac Büro"), (2, "Mac Wohnzimmer"), (3, "Mac"))]
    assert other_server("Verbinde mich mit der Firma", two, de) is None and find_server("Mac", two, de)["id"] == 3
    assert find_server("Mac", two[:2], de) is None and find_server("Mac Büro", two, de)["id"] == 1


def test_what_the_box_sends_is_checked():
    assert servers(json.dumps(THERE)) == THERE
    for bad in ("", "x", "{}", "[1]", "null", '[{"id": 1}]', '[{"id": "x", "name": "a"}]'):
        assert servers(bad) == [], bad


def connect(w, text="Kiste, verbinde mich mit dem Mac.", **fields):
    return ask(w, text, **{"can": 3, "servers": THERE, **fields})


def test_change_to_another_server(w):
    job = connect(w)
    assert job["do"] == "server.2" and job["answer"] == de.SERVER_CHANGE.format(name="MacBook") and not w.calls
    job = connect(w, "Verbinde mich mit zu Hause.")
    assert "do" not in job and job["answer"] == de.SERVER_ALREADY.format(name="Zuhause")
    assert "do" not in connect(w, recorded_at=int(time.time()) - 3600) and "do" not in connect(w, voice=(0.8, 0.3))
    assert "do" not in connect(w, voice=(0.05, 3.0)) and "do" not in connect(w, source="iphone")


def test_brain_changes_the_server(tmp_path):
    wishes = Wishes(tmp_path)
    box = {"source": "box", "can": 3, "servers": THERE}
    wishes.open(box, "owner", False)
    no = wishes.ask("server", "Mäc")
    assert "Zuhause (in use), MacBook (home), Firma (work)" in no and "already" in wishes.ask("server", "Zuhause")
    assert wishes.ask("server", "macbook") is None and wishes.close() == "server.2"
    wishes.open(box, "short", False)
    assert wishes.ask("server", "Firma") and wishes.close() is None
    wishes.open({**box, "can": 2}, "owner", False)
    assert "update" in wishes.ask("server", "Firma")
    wishes.open({**box, "servers": None}, "owner", False)
    assert "only one server" in wishes.ask("server", "Firma")


def test_command_line_for_servers(tmp_path, monkeypatch, capsys):
    from kiste import do
    monkeypatch.setenv("KISTE_DATA", str(tmp_path))
    assert do.main(["server"]) == 2 and do.main(["volume.up", "x"]) == 2 and do.main([]) == 2
    Wishes(tmp_path).open({"source": "box", "can": 3, "servers": THERE}, "owner", False)
    assert do.main(["server", "Firma"]) == 0 and Wishes(tmp_path).close() == "server.5"
