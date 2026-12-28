"""Speech that becomes text in another program: corrected, but never answered, and never kept."""
import json
import threading
import time

import pytest
from fastapi.testclient import TestClient

from kiste import dictation
from kiste.adapters.brain import claude_code
from kiste.api import create_app
from kiste.contracts import BrainError, Capabilities, Done, Say
from kiste.settings import Settings

HEARD = "Tisch dir das Display ist zu krell."
RIGHT = "Kiste, das Display ist zu grell."


class Quick:
    """What a brain with `quick` does. `started` before the text is known, `ended` in every case."""

    def __init__(self, *says, wait=0.0, error=None):
        self.says, self.wait, self.error = says, wait, error
        self.started, self.ended, self.texts, self.instructions = threading.Event(), threading.Event(), [], ""

    def __call__(self, instructions, text):
        self.instructions = instructions
        self.started.set()
        try:
            self.texts.append(text())
            time.sleep(self.wait)
            if self.error:
                raise self.error
            yield from map(Say, self.says)
            yield Done()
        finally:
            self.ended.set()


@pytest.fixture
def dictate(w):
    """Send a recording to the server and look at the answer."""
    api = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    w.heard = HEARD

    def send(quick=None, body=b"RIFF", **params):
        w.server.dictation.quick = quick
        r = api.post("/api/dictate", params=params, content=body, headers={"Content-Type": "audio/wav"})
        return r.json() if r.status_code == 200 else r.status_code
    return send


def test_corrected(dictate, w):
    quick = Quick(RIGHT)
    (w.server.settings.config).mkdir(exist_ok=True)
    (w.server.settings.config / "words.txt").write_text("Kiste\nRulantica\n")
    assert dictate(quick) == {"text": RIGHT, "heard": HEARD, "corrected": True}
    text, seconds = quick.texts[0]
    assert HEARD in text and 3 < seconds < 4 and "Kiste, Rulantica" in quick.instructions
    assert not w.calls and not list(w.jobs.folder.iterdir()), "no question, no job, no recording"


def test_the_brain_starts_while_the_words_are_still_being_heard(w):
    quick = Quick(RIGHT)

    def hear(_path):
        assert quick.started.wait(2)
        return HEARD
    assert dictation.Dictation(hear, quick).write(None)["corrected"]


@pytest.mark.parametrize("quick", [
    Quick("Das Wetter wird morgen schön, mit bis zu zwanzig Grad und wenig Wind aus dem Süden."), Quick(""), Quick(error=BrainError("limit"))])
def test_left_as_heard(dictate, quick):
    assert dictate(quick) == {"text": HEARD, "heard": HEARD, "corrected": False}


def test_too_slow(dictate, monkeypatch):
    monkeypatch.setattr(dictation, "SECONDS", 0.1)
    began = time.monotonic()
    assert dictate(Quick(RIGHT, wait=1.5))["text"] == HEARD and time.monotonic() - began < 1.2


def test_literally(dictate):
    quick = Quick(RIGHT)
    assert dictate(quick, literal="1")["text"] == HEARD and not quick.started.is_set()


def test_nothing_said(dictate, w):
    w.heard, quick = " ", Quick(RIGHT)
    assert dictate(quick) == {"text": "", "heard": "", "corrected": False}
    assert quick.ended.wait(2) and not quick.texts, "the brain that was started already is not needed"
    assert dictate(body=b"") == 400


def test_longer_texts_get_more_time():
    assert dictation.seconds_for("Wort " * 250) == 13


def test_only_a_brain_that_does_nothing_else(world):
    tools = world(brains={"owner": Capabilities(tools=True)})
    assert tools.server.dictation.quick is None, "one with tools could do what is dictated"
    talks = world(brains={"owner": Capabilities()})
    talks.heard, talks.answer = HEARD, ["Kiste, das Display", "ist zu grell."]
    assert talks.server.dictation.write(None)["text"] == RIGHT
    assert world(brains={"owner": Capabilities()}, KISTE_DICTATION_CORRECT="off").server.dictation.quick is None


# ------------------------------------------------------------------ Claude Code

def claude(tmp_path, script):
    program = tmp_path / "claude"
    program.write_text(f"#!/bin/sh\nprintf '%s\\0' \"$@\" > {tmp_path}/argv\n{script}\n")
    program.chmod(0o755)
    return claude_code.create(Settings({"VOICE_DATA": str(tmp_path), "VOICE_CLAUDE_BIN": str(program), "VOICE_BRAIN_DIR": str(tmp_path)}))


def test_claude_code_waits_for_the_text(tmp_path):
    result = json.dumps({"type": "result", "result": RIGHT})
    brain = claude(tmp_path, f"touch {tmp_path}/up; cat > {tmp_path}/in; echo '{result}'")

    def text():
        for _ in range(200):
            if (tmp_path / "up").exists():
                return HEARD, 5
            time.sleep(0.02)
        raise AssertionError("it has to run before the text is known")
    assert Say(RIGHT) in list(brain.quick("Correct it.", text))
    assert json.loads((tmp_path / "in").read_text())["message"]["content"] == HEARD
    args = (tmp_path / "argv").read_text().split("\0")
    assert args[args.index("--tools") + 1] == "" and args[args.index("--effort") + 1] == "low"


@pytest.mark.parametrize("text,error", [(lambda: (HEARD, 0.3), BrainError), (lambda: 1 / 0, ZeroDivisionError)])
def test_claude_code_is_not_left_running(tmp_path, text, error):
    brain = claude(tmp_path, "exec sleep 20")
    began = time.monotonic()
    with pytest.raises(error):
        list(brain.quick("Correct it.", text))
    assert time.monotonic() - began < 5
