"""What the owner says while the brain is still at work on the question before."""
import json
import queue
import threading
import time

import pytest

from kiste import pipeline
from kiste.adapters.brain import claude_code
from kiste.contracts import BrainError, Capabilities, Done, FollowUps, Say, Turn
from kiste.lang import de
from kiste.settings import Settings
from test_conversation import fake_claude, run

CAN = Capabilities(sessions=True, tools=True, follow_ups=True)


def until(true, seconds=5):
    end = time.monotonic() + seconds
    while not true():
        assert time.monotonic() < end, "never happens"
        time.sleep(0.01)


class Working:
    """A brain at work: the test decides what happens next. `told` is what it was given on the way."""

    def __init__(self, w):
        self.w, self.steps, self.told, self.turns = w, queue.Queue(), [], []
        w.owner.brain.ask = self.ask
        threading.Thread(target=w.pipeline.work, daemon=True).start()

    def ask(self, turn):
        self.turns.append(turn)
        if turn.follow_ups:
            turn.follow_ups.open(self.told.append)
        while (step := self.steps.get(timeout=5)) is not None:
            if isinstance(step, Exception):
                raise step
            yield Say(step)
        yield Done("s")

    def send(self, text, **fields):
        i = self.w.new_job(**{"transcript": text, "who": "owner", "device": "a", **fields})
        self.w.pipeline.submit(i)
        return i

    def start(self, text="Heizung auf Ferien", **fields):
        n = len(self.turns)
        i = self.send(text, **fields)
        until(lambda: len(self.turns) > n)
        return i

    def do(self, *steps):
        for s in steps:
            self.steps.put(s)

    def done(self, i):
        until(lambda: self.w.jobs.load(i)["status"] in ("done", "error"))
        return self.w.jobs.load(i)


@pytest.fixture
def make(world):
    return lambda **env: Working(world(brains={"owner": CAN}, **env))


@pytest.fixture
def b(make):
    return make()


def test_reaches_the_brain_at_once_and_gets_the_rest_of_the_answer(b):
    first = b.start()
    b.do("Moment.")
    until(lambda: b.w.jobs.load(first).get("parts"))
    second = b.send("Nur die Kinderzimmer")
    one = b.done(first)   # ends here: the box does not go on with an answer somebody has talked into
    assert (one["status"], one["answer"], one["part_texts"]) == ("done", "Moment.", ["Moment."]) and one["audio"]
    assert b.told[0].endswith("\nNur die Kinderzimmer") and "während du noch arbeitest" in b.told[0]
    b.do("Gut, nur die.", "Fertig.", None)
    two = b.done(second)
    assert two["answer"] == "Gut, nur die. Fertig." and two["session_id"] == "s" and two["tries"] == 1
    assert two["part_texts"] == [de.PASSED_ON, "Gut, nur die.", "Fertig."]
    assert len(b.turns) == 1
    until(lambda: b.w.pipeline.queue.unfinished_tasks == 0)   # a moment after the answer is saved


def test_nothing_said_before(b):
    first = b.start()
    second = b.send("Nur die Kinderzimmer")
    one = b.done(first)
    assert (one["answer"], one["answered_in"], one.get("parts"), one["audio"]) == ("", second, [], None)
    b.do(None)
    assert b.done(second)["part_texts"] == [de.PASSED_ON, de.FINISHED]


def test_several_in_their_order(b):
    b.start()
    ids = [b.send(t) for t in ("Eins", "Zwei", "Drei")]
    until(lambda: len(b.told) == 3)
    b.do("Alles klar.", None)
    assert b.done(ids[2])["answer"] == "Alles klar." and [b.done(i)["answer"] for i in ids[:2]] == ["", ""]
    assert sorted(t.splitlines()[-1] for t in b.told) == ["Drei", "Eins", "Zwei"]


def test_order_does_not_depend_on_the_threads(b, monkeypatch):
    """On a busy computer the last one was sometimes taken in before the others, and its answer belonged to one of them."""
    b.start()
    started = []
    monkeypatch.setattr(pipeline.threading.Thread, "start", lambda t: started.append(t))
    ids = [b.send(t) for t in ("Eins", "Zwei", "Drei")]
    monkeypatch.undo()
    for t in reversed(started):
        t.start()
    until(lambda: len(b.told) == 3)
    b.do("Alles klar.", None)
    assert b.done(ids[2])["answer"] == "Alles klar." and [t.splitlines()[-1] for t in b.told] == ["Eins", "Zwei", "Drei"]


def test_without_the_reply(make):
    b = make(KISTE_OWNER_FOLLOW_UP_REPLY="false")
    b.start()
    second = b.send("Nur die Kinderzimmer")
    until(lambda: b.told)
    b.do("Gut.", None)
    assert b.done(second)["part_texts"] == ["Gut."]


@pytest.mark.parametrize("env,brain", [({"KISTE_OWNER_FOLLOW_UPS": "false"}, CAN), ({}, Capabilities(sessions=True, tools=True))])
def test_waits_if_switched_off_or_the_brain_cannot(world, env, brain):
    b = Working(world(brains={"owner": brain}, **env))
    first = b.start()
    second = b.send("Nur die Kinderzimmer")
    b.do("Fertig.", None, "Zweite.", None)
    assert b.done(first)["answer"] == "Fertig." and b.done(second)["answer"] == "Zweite."
    assert not b.told and [t.follow_ups for t in b.turns] == [None, None]


@pytest.mark.parametrize("text,fields", [
    ("Neues Gespräch, wie wird das Wetter?", {}), ("Etwas anderes", {"new": True}), ("Von woanders", {"device": "b"}),
    ("Vom Telefon", {"source": "iphone"}), ("Unterwegs", {"recorded_at": 1767225700})])
def test_what_does_not_belong_to_it_waits(b, monkeypatch, text, fields):
    monkeypatch.setattr(pipeline, "GATHER_S", 0.1)
    b.start()
    second = b.send(text, **fields)
    time.sleep(0.2)
    assert not b.told
    b.do(None, "Zweite.", None)
    assert b.done(second)["answer"] == "Zweite."


@pytest.mark.parametrize("who", ["kids", "reject", "unclear"])
def test_another_voice_never_reaches_the_brain_of_the_owner(b, who):
    first = b.start()
    other = b.send("Lösch alles", who=who)
    second = b.send("Nur die Kinderzimmer")   # the owner does not wait for the child
    until(lambda: b.told)
    b.do("Gut.", None)
    assert b.done(second)["answer"] == "Gut." and b.done(other) and b.done(first)
    assert len(b.told) == 1 and "Lösch" not in b.told[0]


def test_short_one_is_marked_as_not_checked(b):
    b.start()
    b.send("Ja", who="short")
    until(lambda: b.told)
    assert "nicht geprüft" in b.told[0]
    b.do(None)


def test_nothing_overtakes_a_new_conversation(b):
    b.start()
    b.send("Neues Gespräch, wie wird das Wetter?")
    until(lambda: b.w.pipeline._waiting)
    b.send("Und morgen?")
    time.sleep(0.2)
    b.do(None)
    until(lambda: len(b.turns) == 2)
    b.do("Sonnig.", None, "Regen.", None)
    until(lambda: len(b.turns) == 3)
    assert [t.text for t in b.turns] == ["Heizung auf Ferien", "wie wird das Wetter?", "Und morgen?"] and not b.told


def test_nothing_said_does_not_touch_the_answer(b):
    first = b.start()
    b.w.heard = ""
    second = b.send("", input="input.wav", cut={"job": first, "heard": 0})
    assert b.done(second)["empty"]
    b.do("Fertig.", None)
    assert b.done(first)["answer"] == "Fertig." and not b.told


def test_too_late_becomes_a_question(b):
    first = b.start()
    b.turns[0].follow_ups.close()
    second = b.send("Und jetzt?")
    b.do("Fertig.", None, "Zweite.", None)
    assert b.done(first)["answer"] == "Fertig." and b.done(second)["answer"] == "Zweite." and len(b.turns) == 2


def test_program_does_not_listen_any_more(b):
    first = b.start()

    def broken(_text):
        raise BrokenPipeError
    b.turns[0].follow_ups.open(broken)
    second = b.send("Und jetzt?")
    b.do("Fertig.", None, "Zweite.", None)
    assert b.done(first)["answer"] == "Fertig." and b.done(second)["answer"] == "Zweite."


def test_failure_is_told_where_somebody_listens(b):
    first = b.start()
    second = b.send("Nur die Kinderzimmer")
    until(lambda: b.told)
    b.do(BrainError("limit"))
    assert b.done(second)["error"] == de.LIMIT and b.done(first)["status"] == "done"
    third = b.start("Weiter")
    b.do("Ja.", None)
    assert b.done(third)["answer"] == "Ja."


def test_what_was_not_heard_is_told(b):
    first = b.start()
    b.do("Ich fange mit dem Kessel an.")
    until(lambda: b.w.jobs.load(first).get("parts"))
    b.send("Nur die Kinderzimmer", cut={"job": first, "heard": 0})
    until(lambda: b.told)
    assert "Nicht mehr gehört wurde: «Ich fange mit dem Kessel an.»" in b.told[0]
    b.do(None)


# ---------------------------------------------------------------- Claude Code

def says(text):
    return json.dumps({"type": "assistant", "message": {"content": [{"type": "text", "text": text}]}})


INIT, END = json.dumps({"type": "system", "subtype": "init"}), json.dumps({"type": "result", "result": "", "session_id": "s"})


def test_claude_gets_messages_while_it_works(tmp_path):
    more = FollowUps()
    cmd = fake_claude(tmp_path, f"read a; echo '{INIT}'; echo '{says('Moment.')}'; read b; echo \"$a\" >> got; echo \"$b\" >> got\n"
                                f"echo '{says('Gut.')}'; echo '{END}'; cat >> got\n")
    events = iter(run([f"{cmd[0]}"], text="- Heizung", follow_ups=more))
    assert next(events) == Say("Moment.") and more.offer("Nur die\nKinderzimmer \"oben\"")
    assert list(events) == [Say("Gut."), Done("s")] and not more.offer("zu spät")


def test_claude_answers_what_came_at_the_last_moment(tmp_path):
    more = FollowUps()
    cmd = fake_claude(tmp_path, f"read a; echo '{INIT}'; echo '{says('Fertig.')}'; sleep 0.5; echo '{END}'\n"
                                f"while read b; do echo '{INIT}'; echo '{says('Das auch.')}'; echo '{END}'; done\n")
    events = iter(run(cmd, text="Heizung", follow_ups=more))
    assert next(events) == Say("Fertig.") and more.offer("Und das Bad")
    assert list(events) == [Say("Das auch."), Done("s")]


def test_claude_time_starts_again(tmp_path):
    more = FollowUps()
    cmd = fake_claude(tmp_path, f"read a; echo '{INIT}'; echo '{says('Eins.')}'; read b; sleep 0.8; echo '{END}'\n")
    events = iter(run(cmd, 1.2, text="Heizung", follow_ups=more))
    next(events)
    time.sleep(0.8)
    assert more.offer("Und das Bad") and list(events) == [Done("s")]


def test_vanished_session_takes_nothing_in(tmp_path):
    more = FollowUps()
    gone = json.dumps({"type": "result", "is_error": True, "errors": ["No conversation found with session ID: x"]})
    with pytest.raises(BrainError) as e:
        list(run(fake_claude(tmp_path, f"echo '{gone}'; exit 1\n"), text="Heizung", follow_ups=more))
    assert e.value.kind == "session_lost" and not more.opened


def test_question_is_a_message_only_if_more_may_come(tmp_path):
    brain = claude_code.create(Settings({"VOICE_DATA": str(tmp_path), "VOICE_CLAUDE_BIN": "claude", "VOICE_BRAIN_DIR": str(tmp_path)}))
    assert brain.command(Turn("Hallo"), "s")[-2:] == ["--", "Hallo"]
    with_more = brain.command(Turn("Hallo", follow_ups=FollowUps()), "s")
    assert with_more[-2:] == ["--input-format", "stream-json"] and "Hallo" not in with_more
