""" "Learn my voice": five sentences, then the check is on. In doubt nobody else gets in."""
import json

import numpy as np
import pytest

import speaker
from kiste import lesson
from kiste.lang import de, en

ME, OTHER = np.array([1, 0, 0], np.float32), np.array([0, 1, 0], np.float32)


@pytest.fixture
def new(world, monkeypatch):
    """A fresh server: no voice, no setting. `say` is one recording of `voice`."""
    def make(**env):
        w = world(**{"VOICE_SPEAKER": "", **env})
        w.profile.unlink(missing_ok=True)
        w.speaking = ME
        monkeypatch.setattr(speaker, "extractor", lambda: None)
        monkeypatch.setattr(speaker, "embed_file", lambda *_: (w.speaking, 3.0))

        def score(_path):
            known = speaker.load_profile()
            return (max(float(w.speaking @ c) for c in known.values()), 3.0) if known else (None, 0.0)
        monkeypatch.setattr(speaker, "score_file", score)

        def say(text, **fields):
            w.heard = text
            return w.ask(**fields)
        w.say = say
        w.server.voices.mode = w.server._voice_check()
        return w
    return make


def repeat(w, sentences=de.LESSON_SENTENCES, **fields):
    return [w.say(s, **fields) for s in sentences]


def test_the_whole_lesson(new):
    w = new()
    assert w.server.voices.mode == "off"
    first = w.say("Lerne meine Stimme.")
    assert first["status"] == "done" and first["audio"] and de.LESSON_SENTENCES[0] in first["answer"]
    answers = repeat(w)
    for a, sentence in zip(answers, de.LESSON_SENTENCES[1:]):
        assert sentence in a["answer"]
    assert answers[-1]["answer"] == de.LESSON_DONE and not w.turns   # the brain has heard nothing of it
    assert w.server.voices.mode == "on" == w.server._voice_check()   # also after a restart
    assert w.say("Wie spät ist es?")["status"] == "done" and len(w.turns) == 1
    w.speaking = OTHER
    assert w.say("Wie spät ist es?")["who"] == "kids"


def test_something_else_does_not_count(new, monkeypatch):
    w = new()
    w.say("Lerne meine Stimme")
    for text in ("Wie spät ist es?", ""):
        assert de.LESSON_SENTENCES[0] in w.say(text)["answer"]
    monkeypatch.setattr(speaker, "embed_file", lambda *_: (None, 0.4))
    assert de.LESSON_SENTENCES[0] in w.say(de.LESSON_SENTENCES[0])["answer"]
    assert not w.turns and not w.profile.exists()


def test_cancel_and_too_late(new, monkeypatch):
    w = new()
    w.say("Lerne meine Stimme")
    assert w.say("Abbrechen.")["answer"] == de.LESSON_CANCELLED
    assert w.say("Wie spät ist es?")["answer"] == "Es ist drei Uhr."
    w.say("Lerne meine Stimme")
    monkeypatch.setattr(lesson.time, "time", lambda t=lesson.time.time: t() + lesson.LASTS_S + 1)
    assert w.say("Wie spät ist es?")["answer"] == "Es ist drei Uhr."


def test_a_restart_in_the_middle(new):
    """The recording belongs to the lesson: it was not checked, so the brain must not get it."""
    w = new()
    assert w.say(de.LESSON_SENTENCES[2], lesson=True)["answer"] == de.LESSON_OVER and not w.turns


def test_no_restart_in_the_middle(new, monkeypatch):
    """`kiste restart` waits for a pause, and the user is only getting ready for the next sentence."""
    w = new()
    monkeypatch.setattr(w.pipeline, "_last", -1000.0)
    assert w.pipeline.idle_s() > 900
    w.say("Lerne meine Stimme")
    assert w.pipeline.idle_s() == 0
    w.say("Abbrechen")
    assert w.pipeline.idle_s() > 900


def test_two_people_are_not_one_voice(new):
    w = new()
    w.say("Lerne meine Stimme")
    for i, s in enumerate(de.LESSON_SENTENCES):
        w.speaking = OTHER if i % 2 else ME
        last = w.say(s)
    assert last["answer"] == de.LESSON_FAILED and not w.profile.exists() and w.server.voices.mode == "off"


def test_another_voice_cannot_take_over(new):
    w = new(VOICE_KIDS="off")
    w.say("Lerne meine Stimme")
    repeat(w)
    before = w.profile.read_text()
    w.speaking = OTHER
    assert w.say("Lerne meine Stimme")["who"] == "reject"
    w.speaking = ME
    assert de.LESSON_SENTENCES[0] in w.say("Lerne meine Stimme")["answer"]   # the owner learns anew, the other one butts in
    w.speaking = OTHER
    assert all(a["error"] == de.UNKNOWN_VOICE for a in repeat(w))
    assert w.profile.read_text() == before


def test_a_short_unchecked_recording_starts_nothing(new, monkeypatch):
    w = new()
    w.say("Lerne meine Stimme")
    repeat(w)
    monkeypatch.setattr(speaker, "score_file", lambda _: (0.3, 0.8))
    j = w.say("Lerne meine Stimme")
    assert (j["who"], j["answer"]) == ("short", de.TOO_SHORT) and w.server.voices.lesson.source is None


def test_only_the_device_that_learns(new):
    w = new()
    w.say("Lerne meine Stimme", source="iphone")
    assert w.say(de.LESSON_SENTENCES[0], source="box")["answer"] == "Es ist drei Uhr."
    assert de.LESSON_SENTENCES[1] in w.say(de.LESSON_SENTENCES[0], source="iphone")["answer"]


def test_a_second_device_that_is_refused_starts_with_text(new):
    """Another microphone sounds different. The text needs the token, so it is the owner."""
    w = new(VOICE_KIDS="off")
    w.say("Lerne meine Stimme")
    repeat(w)
    w.speaking = OTHER   # the same person on the phone
    assert w.say("Lerne meine Stimme", source="iphone")["who"] == "reject"
    i = w.new_job(transcript="Lerne meine Stimme", source="iphone-text")
    w.pipeline.process(i)
    assert repeat(w, source="iphone")[-1]["answer"] == de.LESSON_DONE
    assert set(speaker.load_profile()) == {"box", "iphone"} and w.say("Wie spät ist es?", source="iphone")["who"] == "owner"


def test_learning_again_replaces_only_this_device(new):
    w = new()
    speaker.save({"iphone": [0, 0, 1]}, {}, True)
    assert speaker.learn("box", [ME] * 5, 0.4) and speaker.learn("box", [OTHER] * 5, 0.4)
    assert {k: v.tolist() for k, v in speaker.load_profile().items()} == {"iphone": [0, 0, 1], "box": [0, 1, 0]} and w


def test_on_without_a_voice_can_learn(new):
    """The first one who asks is the owner. Anything else is still refused."""
    w = new(VOICE_SPEAKER="on")
    assert w.say("Wie spät ist es?")["error"] == de.NO_VOICE_LEARNED
    assert w.say("Lerne meine Stimme")["status"] == "done"
    assert repeat(w)[-1]["answer"] == de.LESSON_DONE and w.say("Wie spät ist es?")["who"] == "owner"


@pytest.mark.parametrize("mode", ["off", "log"])
def test_the_settings_win(new, mode):
    w = new(VOICE_SPEAKER=mode)
    w.say("Lerne meine Stimme")
    assert repeat(w)[-1]["answer"] == de.LESSON_DONE_CHECK_OFF and w.server.voices.mode == mode


def test_the_check_does_not_switch_itself_off(new):
    w = new()
    w.profile.write_text(json.dumps({"model": "x", "profiles": {}}))   # learned from recordings: only the settings count
    assert w.server._voice_check() == "off"
    w.profile.write_text("{broken")
    assert w.server._voice_check() == "on"
    speaker.save({"box": [1, 0, 0]}, {}, True)
    assert speaker.check_wanted()


def test_voiceprints_of_another_model_are_dropped(new):
    w = new()
    w.profile.write_text(json.dumps({"model": "older.onnx", "profiles": {"iphone": [1, 0]}}))
    assert speaker.learn("box", [ME] * 5, 0.4) and set(speaker.load_profile()) == {"box"}


@pytest.mark.parametrize("lang", [de, en])
def test_sentences(lang):
    assert len(lang.LESSON_SENTENCES) == 5
    for i, s in enumerate(lang.LESSON_SENTENCES):
        assert [j for j, t in enumerate(lang.LESSON_SENTENCES) if lesson.repeated(s, t)] == [i] and not lang.LESSON_CANCEL.search(s)
