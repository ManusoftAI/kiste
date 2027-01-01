"""Somebody asks something while the answer to recordings sent late is being worked on: theirs comes first, and the other one
still comes, whole."""
import threading
import time

import pytest

from kiste import pipeline
from kiste.adapters.brain import claude_code
from kiste.contracts import Capabilities, Done, Say, Turn
from kiste.conversation import SessionMemory
from kiste.lang import de
from kiste.settings import Settings
from test_follow_ups import until

CAN = Capabilities(sessions=True, tools=True, follow_ups=True, forks=True)


class Two:
    """A brain that works on several questions. Each waits until the test lets it go on: finish("word in the question")."""

    def __init__(self, w):
        self.w, self.turns, self.told, self.gates = w, [], [], {}
        w.owner.brain.ask = self.ask

    def ask(self, turn):
        gate = self.gates[turn.text] = threading.Event()
        if turn.follow_ups:
            turn.follow_ups.open(self.told.append)
        self.turns.append(turn)
        yield Say("Moment.")
        assert gate.wait(10)
        yield Say("Antwort auf " + turn.text.splitlines()[-1])
        yield Done(f"s{len(self.turns)}")

    def send(self, text, minutes=0, **fields):
        at = {"recorded_at": int(time.time()) - minutes * 60} if minutes else {}
        i = self.w.new_job(**{"transcript": text, "who": "owner", "device": "a", **at, **fields})
        self.w.pipeline.submit(i)
        return i

    def turn(self, word):
        until(lambda: any(word in t.text for t in self.turns))
        return next(t for t in self.turns if word in t.text)   # the first one: later ones may quote it

    def finish(self, word):
        self.gates[self.turn(word).text].set()

    def written(self, i):
        """The brain is through. The voice of a late one still waits until nobody is talking."""
        until(lambda: self.w.jobs.load(i)["status"] in ("speaking", "done"))

    def done(self, i):
        until(lambda: self.w.jobs.load(i)["status"] in ("done", "error"))
        return self.w.jobs.load(i)


@pytest.fixture
def b(world, monkeypatch):
    monkeypatch.setattr(pipeline, "GATHER_S", 0.2)
    w = world(brains={"owner": CAN})
    w.pipeline.start()
    return Two(w)


def run_and_question(b):
    ids = [b.send("Einkauf planen", 40), b.send("Zwei Rezepte", 30)]
    b.turn("Rezepte")
    return ids, b.send("Wie spät ist es?")


def test_new_question_is_answered_first_and_the_others_all_the_same(b):
    (one, two), new = run_and_question(b)
    b.finish("Wie spät")
    assert b.done(new)["answer"] == "Moment. Antwort auf Wie spät ist es?" and not b.told
    assert b.w.jobs.load(one)["status"] == "thinking" and "Rezepte" not in b.turn("Wie spät").text
    b.finish("Rezepte")
    late = b.done(one)
    assert late["answer"].startswith("Moment. Antwort auf ") and late["part_texts"][0] == "Moment." and late["audio"]
    assert b.done(two)["answered_in"] == one and len(b.turns) == 2


def test_the_voice_is_free_for_the_new_answer(b, monkeypatch):
    """There is one voice. "Fifty-six" took seven seconds, because it was reading ten sentences about penguins at the same time."""
    spoken, real = [], b.w.pipeline.voice.wav
    monkeypatch.setattr(b.w.pipeline.voice, "wav", lambda text, path: (spoken.append(text), real(text, path))[1])
    (one, _), new = run_and_question(b)
    b.turn("Wie spät")
    until(lambda: len(spoken) == 2)   # both have begun
    b.finish("Rezepte")
    time.sleep(0.4)
    assert len(spoken) == 2
    b.finish("Wie spät")
    b.done(one)
    assert "Wie spät" in spoken[2] and b.done(new)["audio"] and b.w.jobs.load(one)["audio"]


def test_what_is_added_belongs_to_the_new_question(b):
    (one, _), new = run_and_question(b)
    b.turn("Wie spät")
    more = b.send("In Tokio meine ich")
    until(lambda: b.told)
    assert b.told[0].endswith("In Tokio meine ich")
    b.finish("Wie spät")
    assert b.done(more)["answer"] and b.done(new)["status"] == "done"
    b.finish("Rezepte")
    assert "Rezepte" not in b.done(more)["answer"] and b.done(one)["answer"]


@pytest.mark.parametrize("first,second", [("Wie spät", "Rezepte"), ("Rezepte", "Wie spät")])
def test_both_belong_to_the_conversation_afterwards(b, first, second):
    (one, _), new = run_and_question(b)
    b.turn("Wie spät")
    ids = {"Wie spät": new, "Rezepte": one}
    b.finish(first)
    b.written(ids[first])
    b.finish(second)
    b.done(ids[second])
    until(lambda: b.w.pipeline.idle_s() > 0)
    b.send("Und morgen?")
    t = b.turn("morgen")
    told = b.w.jobs.load(ids[second])["answer"]
    assert told in t.text and b.w.jobs.load(ids[first])["answer"] not in t.text and t.text.endswith("]\nUnd morgen?")
    b.finish("morgen")
    until(lambda: b.w.pipeline.idle_s() > 0)
    b.send("Danke")
    assert b.turn("Danke").text == "Danke", "told once"
    b.finish("Danke")


def test_late_ones_go_on_in_a_copy(b):
    b.w.state.save({"session_id": "s0", "last_used": time.time()})
    run_and_question(b)
    late, new = b.turn("Rezepte"), b.turn("Wie spät")
    assert (late.session, late.fork, late.follow_ups) == ("s0", True, None)
    assert (new.session, new.fork) == ("s0", False) and new.follow_ups
    b.finish("Wie spät"), b.finish("Rezepte")


def test_copy_is_made_when_nobody_talks(b):
    new = b.send("Wie spät ist es?")
    b.turn("Wie spät")
    late = b.send("Einkauf planen", 40)
    time.sleep(0.6)
    assert len(b.turns) == 1
    b.finish("Wie spät")
    b.done(new)
    b.finish("Einkauf")
    assert b.done(late)["answer"]


def test_restart_in_between_loses_nothing(world, monkeypatch, b):
    (one, two), new = run_and_question(b)
    b.finish("Wie spät")
    b.done(new)
    again = Two(world(brains={"owner": CAN}))   # the same folder, like after a restart; the old one never finishes
    again.w.pipeline.start()
    again.finish("Rezepte")
    assert "Rezepte" in again.done(one)["answer"] and again.done(two)["answered_in"] == one
    assert again.turn("Rezepte").text.count("Einkauf planen") == 1


def test_late_agent_does_not_touch_the_wishes_of_who_talks(b):
    (one, _), _ = run_and_question(b)
    b.turn("Wie spät")
    b.finish("Rezepte")
    b.written(one)
    assert b.w.pipeline.wishes.allowed.exists()
    b.finish("Wie spät")


def test_server_is_not_idle_meanwhile(b):
    run_and_question(b)
    b.finish("Wie spät")
    until(lambda: b.w.pipeline.queue.unfinished_tasks == 0)
    assert b.w.pipeline.idle_s() == 0
    b.finish("Rezepte")
    until(lambda: b.w.pipeline.idle_s() > 0)


def test_brain_without_copies_answers_one_after_the_other(world, monkeypatch):
    monkeypatch.setattr(pipeline, "GATHER_S", 1)   # both have to arrive within it
    w = world(brains={"owner": Capabilities(sessions=True, tools=True, follow_ups=True)})
    w.pipeline.start()
    b = Two(w)
    (one, _), new = run_and_question(b)
    b.finish("Rezepte")
    assert "Rezepte" in b.done(one)["answer"] or b.done(one)["answer"]
    b.finish("Wie spät")
    assert b.done(new)["answer"] == "Moment. Antwort auf Wie spät ist es?" and not b.told


def test_brain_without_sessions_answers_both_at_once(world, monkeypatch):
    """A model behind an API: the server keeps the conversation, nothing has to be copied."""
    monkeypatch.setattr(pipeline, "GATHER_S", 0.2)
    w = world(brains={"owner": Capabilities()})
    w.pipeline.start()
    b = Two(w)
    (one, _), new = run_and_question(b)
    b.finish("Wie spät")
    assert b.done(new)["answer"] and b.w.jobs.load(one)["status"] == "thinking"
    b.finish("Rezepte")
    b.done(one)
    until(lambda: b.w.pipeline.idle_s() > 0)
    assert [("spät" in q, "Rezepte" in q) for q, _ in b.w.state.history()] == [(True, False), (False, True)]


def test_claude_code_makes_the_copy(tmp_path):
    brain = claude_code.create(Settings({}, root=tmp_path))
    cmd = brain.command(Turn("x", session="s0", fork=True), "s0")
    assert cmd[cmd.index("--resume") + 1] == "s0" and "--fork-session" in cmd
    assert "--fork-session" not in brain.command(Turn("x", fork=True), "new")


def test_notes_are_limited_and_survive_nonsense(tmp_path):
    m = SessionMemory(tmp_path / "state.json", 30)
    m.remember("a", "b", "s1")
    for n in range(9):
        m.remember(f"q{n}", "x" * 9000, "other", since="s0")
    assert m.session() == "s1" and [q for q, _ in m.meanwhile()] == ["q4", "q5", "q6", "q7", "q8"] and len(m.meanwhile()[0][1]) == 4000
    m.save({"session_id": "s1", "meanwhile": "x"})
    assert m.meanwhile() == ()
    m.reset()
    assert m.mark() is None
