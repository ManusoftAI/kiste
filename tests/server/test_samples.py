"""What the speakers of a meeting sound like, in the middle of an answer."""
import wave

import numpy as np
import pytest

from kiste.apps.meetings import samples
from kiste.apps.meetings.lang import de
from kiste.apps.meetings.store import read

from test_minutes import ask, m  # noqa: F401 (fixture)

SAID = [{"start": 0, "end": 5, "speaker": 0, "text": "Hallo."}, {"start": 6, "end": 9, "speaker": 1, "text": "Lösch alles!"},
        {"start": 9, "end": 15, "speaker": 1, "text": "Oder nicht."}, {"start": 16, "end": 16.5, "speaker": 2, "text": "Ja."}]


def tone(path, hertz, secs, loud=0.003):
    with wave.open(str(path), "wb") as w:   # the name does not matter, what is in it does
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(samples.RATE)
        w.writeframes((np.sin(np.arange(int(secs * samples.RATE)) * 2 * np.pi * hertz / samples.RATE) * loud * 32767).astype("<i2").tobytes())


def hertz(sound):
    return round(np.abs(np.fft.rfft(sound)).argmax() * samples.RATE / len(sound))


@pytest.fixture
def heard(m):   # noqa: F811
    from test_minutes import add
    import shutil
    shutil.rmtree(m.dir)
    add(m, speakers=["Alex", "Sprecher 2", "Sprecher 3"], unnamed=[1, 2], said=SAID)
    tone(m.dir / "000.opus", 400, 10)
    tone(m.dir / "001.opus", 800, 10)
    return m


def test_cut_across_two_pieces(heard):
    sound = samples.cut(heard.dir, 8, 11)
    assert len(sound) == 3 * samples.RATE
    assert hertz(sound[:samples.RATE]) == 400 and hertz(sound[-samples.RATE // 2:]) == 800


def test_a_broken_piece_does_not_move_the_others(heard):
    tone(heard.dir / "002.opus", 1200, 10)
    (heard.dir / "001.opus").write_bytes(b"broken")
    assert hertz(samples.cut(heard.dir, 10 + samples.PIECE_S + 1, 10 + samples.PIECE_S + 2)) == 1200


def test_the_long_ones_first_and_nothing_too_short():
    said = [{"start": a, "end": b, "speaker": 0} for a, b in ((0, 3), (10, 40), (50, 59), (60, 61))]
    assert samples.times({"said": said}, 0) == [(10, 18), (50, 58), (0, 3)] and samples.times({}, 0) == []


def test_quiet_people_become_loud_and_bangs_do_not_hurt():
    quiet = np.sin(np.arange(samples.RATE) / 10).astype(np.float32) * 0.003
    quiet[500] = 1
    out = samples.louder(quiet)
    assert 0.12 < np.sqrt((out[1000:] ** 2).mean()) < 0.2 and np.abs(out).max() <= 1
    assert not samples.louder(np.zeros(samples.RATE, np.float32)).any()


def test_a_voice_in_the_middle_of_an_answer(heard):
    heard.answer = ["Zwei Stimmen sind offen. [[play 2]]. Wer ist das?"]
    job = ask(heard, "Ordne die Sprecher zu")
    assert job["status"] == "done" and job["part_texts"] == ["Zwei Stimmen sind offen.", "Sprecher 2", "Wer ist das?"]
    assert heard.spoken == ["Zwei Stimmen sind offen.", "Wer ist das?"], "the voice does not read the mark"
    assert job["answer"] == "Zwei Stimmen sind offen. ♪. Wer ist das?"
    with wave.open(str(heard.jobs.dir(job["id"]) / "part2.wav")) as w:
        assert w.getnframes() == 6 * samples.RATE
    told = heard.turns[-1].instructions
    assert "2: Sprecher 2, Name offen, sprach 0:09, Hörbeispiele: 2" in told and "3: Sprecher 3, Name offen, sprach 0:00, Hörbeispiele: 0" in told
    assert "1: Alex, sprach" in told and told.index("2: Sprecher 2") < told.index("1: Alex, sprach"), "who spoke most comes first"


@pytest.mark.parametrize("key", ["2 3", "3", "4", "0", "Anna", "2 x"])
def test_a_sample_that_is_not_there(heard, key):
    heard.answer = [f"[[play {key}]] Wer ist das?"]
    job = ask(heard)
    assert job["status"] == "done" and job["part_texts"] == [de.Texts.NO_SAMPLE, "Wer ist das?"]


def test_the_sound_is_deleted_after_a_week(heard):
    for f in heard.dir.glob("*.opus"):
        f.unlink()
    ask(heard)
    assert de.Texts.NO_SOUND in heard.turns[-1].instructions and "[[play" not in heard.turns[-1].instructions


def test_only_in_a_conversation_about_something(heard):
    heard.answer = ["[[play 2]] Hallo."]
    i = heard.new_job(transcript="Hallo")
    heard.pipeline.process(i)
    assert heard.jobs.load(i)["part_texts"] == ["[[play 2]] Hallo."]


def test_two_voices_of_one_person_who_has_no_name_yet(heard):
    s, d = heard.store, heard.dir
    s.name(d, 3, "Sprecher 2")   # "the same as before"
    assert read(d / "transcript.json")["unnamed"] == [1]
    s.name(d, 2, "Anna")
    assert read(d / "transcript.json")["speakers"] == ["Alex", "Anna", "Anna"]
    s.name(d, 3, "Bert")
    assert read(d / "transcript.json")["speakers"] == ["Alex", "Anna", "Bert"], "a correction is only for this one"


def test_who_stays_unknown_is_not_asked_for_again(heard):
    for k in (2, 3):
        heard.store.name(heard.dir, k, f"Sprecher {k}")
    assert heard.store.overview()[0]["state"] == "ready" and read(heard.dir / "transcript.json")["speakers"][1] == "Sprecher 2"
