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
