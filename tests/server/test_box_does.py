"""Commands for the box: what it may do is in the message with the answer, and only while somebody is waiting for it."""
import time

import pytest

from kiste.commands import BOX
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
