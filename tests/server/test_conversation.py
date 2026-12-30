"""The owner's conversation: notes to the model, new conversation, errors, splitting the answer."""
import json
import stat
import threading
import time

import pytest
from fastapi.testclient import TestClient

from kiste import speech
from kiste.adapters.brain import _claude
from kiste.api import create_app
from kiste.contracts import BrainError, Done, Say
from kiste.conversation import HistoryMemory, Summaries, conversations
from kiste.lang import de
from kiste.pipeline import Spoken


def until(reached, secs=5):
    end = time.monotonic() + secs
    while not reached():
        assert time.monotonic() < end, "nothing happens"
        time.sleep(0.01)


@pytest.mark.parametrize("said,rest", [("Neues Gespräch", ""), ("Neues Gespräch. Wie spät ist es?", "Wie spät ist es?")])
def test_new_conversation(w, said, rest):
    w.state.save({"session_id": "alt", "last_used": time.time()})
    w.heard = said
    j = w.ask()
    if rest:
        assert w.calls == [("owner", rest)]
    else:
        assert j["answer"] == "Okay, neues Gespräch." and not w.calls and w.state.load() == {}


def test_nothing_understood_keeps_interruption(w):
    a = w.ask()
    w.jobs.update(a["id"], part_texts=["Eins.", "Zwei."])
    w.heard = ""
    j = w.ask(cut={"job": a["id"], "heard": 1})
    assert j["error"] == "Ich habe nichts verstanden."
    w.heard = "Weiter?"
    w.ask()
    assert "Zwei." in w.calls[0][1] and "Eins." not in w.calls[0][1]
    w.ask()
    assert "Zwei." not in w.calls[0][1], "the note only once"


@pytest.mark.parametrize("error,says", [
    (_claude.error("Claude error: You've hit your session limit · resets 3pm"), "Kontingent"),
    (_claude.error("Claude error: Claude usage limit reached"), "Kontingent"),
    (_claude.error("Claude gave no result (exit 1): /home/x Traceback"), de.FAILED),
    (KeyError("x"), de.FAILED),
    (BrainError("timeout"), "zu lange"),
    (Spoken("Bitte lauter."), "Bitte lauter."),
])
def test_errors_are_plain_sentences(w, error, says):
    w.answer, w.error = [], error
    j = w.ask()
    assert j["status"] == "error" and says in j["error"] and j["audio"]
    assert (str(error) or de.TIMEOUT)[:40] in j["detail"]


def test_quick_failure_after_the_first_sentence_is_spoken(w):
    """The brain fails before the first sentence is voiced: the box played only that one and hid the error."""
    speak = w.server.voice.tts.speak
    w.server.voice.tts.speak = lambda text: (time.sleep(0.2), speak(text))[1]
    w.answer, w.error = ["Moment."], BrainError("limit")
    j = w.ask()
    assert " ".join(j["part_texts"]) == f"Moment. {de.LIMIT}"


def fake_claude(tmp_path, script):
    f = tmp_path / "claude"
    f.write_text("#!/bin/sh\n" + script)
    f.chmod(f.stat().st_mode | stat.S_IXUSR)
    return [str(f)]


class NoUsage:
    def record(self, _event):
        pass


def run(cmd, timeout=10, **kw):
    return _claude.run(cmd, "/", timeout, NoUsage(), **kw)


def test_run_claude_reads_stream(tmp_path):
    lines = [{"type": "assistant", "message": {"content": [{"type": "text", "text": "Eins."}]}}, "kein json",
             {"type": "result", "result": "Eins.", "session_id": "s"}]
    text = "\n".join(x if isinstance(x, str) else json.dumps(x) for x in lines)
    assert list(run(fake_claude(tmp_path, f"cat <<'X'\n{text}\nX\n"))) == [Say("Eins."), Done("s")]


def test_run_claude_timeout(tmp_path):
    killed = []
    with pytest.raises(BrainError) as e:
        list(run(fake_claude(tmp_path, "exec sleep 20\n"), 0.3, on_kill=lambda: killed.append(1)))
    assert e.value.kind == "timeout" and killed


def test_run_claude_crash_keeps_reason(tmp_path):
    with pytest.raises(BrainError, match="kaputt"):
        list(run(fake_claude(tmp_path, "echo kaputt >&2; exit 3\n")))


def test_late_note(w):
    for ago, late in ((None, False), (60, False), (600, True)):
        w.ask(**({"recorded_at": int(time.time()) - ago} if ago else {}))
        assert ("offline" in w.calls[0][1]) == late


@pytest.mark.parametrize("text,want", [
    ("Am 9. Januar um acht. Dann Schluss.", ["Am 9. Januar um acht.", "Dann Schluss."]),
    ("Vom 9. bis 11. März. Ja.", ["Vom 9. bis 11. März.", "Ja."]),
    ("Das geht, z. B. morgen. Gut!", ["Das geht, z. B. morgen.", "Gut!"]),
    ("", []),
])
def test_sentences(text, want):
    assert speech.split_sentences(text, de) == want


def test_chunks_lose_nothing():
    text = " ".join(f"Das ist Satz Nummer {i} von einigen." for i in range(40))
    chunks = speech.chunk_answer(text, de)
    assert " ".join(chunks) == text and 1 < len(chunks) < 40
    assert speech.chunk_answer("Okay. Ich mache das gleich.", de) == ["Okay. Ich mache das gleich."]


@pytest.mark.parametrize("md,want", [("**Fett** und `Code`", "Fett und Code"), ("[Seite](https://x.de)", "Seite"),
                                     ("# Titel", "Titel")])
def test_speakable(md, want):
    assert speech.speakable(md).strip() == want


def test_nothing_said_does_not_wait_for_the_question_before(w):
    """Pressed by accident while a long answer was read out: "I did not understand anything" came 46 s later."""
    w.gate = threading.Event()
    threading.Thread(target=w.pipeline.work, daemon=True).start()
    a = w.new_job(input="input.wav", who="owner")
    w.pipeline.submit(a)
    until(lambda: w.calls)
    w.heard = ""
    b = w.new_job(input="input.wav", who="short", cut={"job": a, "heard": 0})
    w.pipeline.submit(b)
    until(lambda: w.jobs.load(b)["status"] == "error")
    j = w.jobs.load(b)
    assert j["error"] == de.NOT_UNDERSTOOD and j["empty"] and j["audio"]
    assert w.jobs.load(a)["status"] == "thinking"
    w.heard = "Ja."   # something was said: it waits for its turn
    c = w.new_job(input="input.wav", who="short")
    w.pipeline.submit(c)
    until(lambda: w.jobs.load(c).get("transcript"))
    assert len(w.calls) == 1
    w.gate.set()
    until(lambda: w.jobs.load(c)["status"] == "done")
    assert len(w.calls) == 2 and w.jobs.load(a)["status"] == "done"


def test_answer_that_goes_on_was_not_cut_short(w):
    a = w.ask()
    w.jobs.update(a["id"], part_texts=["Eins.", "Zwei.", "Drei."])
    w.heard = ""
    w.ask(cut={"job": a["id"], "heard": 1})
    w.pipeline.interruptions.goes_on("another", 3)
    w.pipeline.interruptions.goes_on(a["id"], 2)
    w.pipeline.interruptions.goes_on(a["id"], 3)
    w.heard = "Danke."
    w.ask()
    assert "Drei." not in w.calls[0][1] and "Zwei." not in w.calls[0][1]


# ------------------------------------------------------------------ older ones

def test_older_conversations_can_be_read_and_gone_on_with(w):
    api = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})

    def said(i, session, question, **more):
        w.jobs.save({"id": str(i), "created": f"2026-12-0{i}T10:00:00+00:00", "status": "done", "who": "owner", "transcript": question,
                     "answer": f"Antwort {i}", "session_id": session, **more})
    first_id = "11111111-aaaa-4bbb-8ccc-000000000001"
    said(1, "a", "Wie geht der Zaun?", id=first_id, parts=["part1.m4a", "part2.m4a"], do="open.meetings", updated="2026-12-01T10:00:09+00:00")
    said(2, "b", "Was kostet Farbe?")
    said(3, "a", "Und danach?")
    said(4, "k", "Warum ist der Himmel blau?", who="kids")
    said(5, "m", "Was war im Meeting?", about="meetings:1")
    said(6, None, "Lauter")
    w.jobs.save({"id": "7", "created": "2026-12-07T10:00:00+00:00", "status": "done", "who": "owner", "transcript": "Und noch das.", "answer": "", "answered_in": "3"})
    out = api.get("/api/conversations").json()["conversations"]
    assert [(c["id"], c["n"], c["title"], c["on"]) for c in out] == [("a", 2, "Wie geht der Zaun?", False), ("b", 1, "Was kostet Farbe?", False)]
    turns = api.get("/api/conversations/a").json()["turns"]
    short = api.get("/api/conversations/a", params={"last": 1, "chars": 3}).json()["turns"]   # for a small display
    assert len(short) == 1 and short[0]["t"] == turns[-1]["t"] and short[0]["answer"] == turns[-1]["answer"][:3] + "…"
    assert [(t["question"], t["answer"]) for t in turns] == [("Wie geht der Zaun?", "Antwort 1"), ("Und danach?\nUnd noch das.", "Antwort 3")]
    assert [t["job"] for t in turns] == [first_id, ""], "only what is still there can be heard again"
    before = w.jobs.load(first_id)
    first = api.get(f"/api/jobs/{first_id}/next?after=0&wait=0").json()
    assert (first["ready"], first["part"], first["more"], "do" in first) == ("yes", 1, "yes", False), "and it does nothing a second time"
    assert w.jobs.load(first_id) == before and not w.calls, "nobody is asked for it, and it is no new answer for the box"
    assert api.post("/api/conversations/b/continue").json() == {"ok": True}
    assert w.owner.memory.session() == "b" and api.get("/api/conversations").json()["conversations"][1]["on"]
    assert api.get("/api/conversations/k").status_code == 404 == api.post("/api/conversations/nope/continue").status_code
    assert TestClient(create_app(w.server)).get("/api/conversations").status_code == 401


def test_brains_without_sessions_have_them_too():
    def job(i, minute, **more):
        return {"id": str(i), "created": f"2026-12-01T10:{minute:02}:00+00:00", "status": "done", "who": "owner", "transcript": f"F{i}", "answer": f"A{i}", "session_id": None, **more}
    found = conversations([job(1, 0), job(2, 10), job(3, 50), job(4, 51, new=True)], False, 30)
    assert [(c["id"], len(c["turns"])) for c in found] == [("1", 2), ("3", 1), ("4", 1)]
    memory = HistoryMemory(30, turns=1)
    memory.go_on("1", [("F1", "A1"), ("F2", "A2")])
    assert memory.history() == (("F2", "A2"),)


def test_after_going_on_the_next_question_stays_in_the_old_one():
    def job(i, minute, **more):
        return {"id": str(i), "created": f"2026-12-01T{10 + minute // 60}:{minute % 60:02}:00+00:00", "status": "done", "who": "kids", "transcript": f"F{i}", "answer": f"A{i}", **more}
    found = conversations([job(1, 0), job(2, 60), job(3, 120, older="1"), job(4, 121), job(5, 122, who="owner"), job(6, 123, fixed=True)], False, 10, kids=True)
    assert [(c["id"], len(c["turns"])) for c in found] == [("2", 1), ("1", 3)]


def test_a_conversation_gets_a_summary_when_it_is_over(tmp_path):
    asked = []

    def sum_up(_instructions, text):
        asked.append(text)
        if "Bombe" in text:
            raise RuntimeError
        return ' "Zaun streichen, am besten im\nMärz." '

    def talk(key, *questions, ago=600):
        return {"id": key, "t": time.time() - ago, "turns": [{"t": 0, "question": q, "answer": "A"} for q in questions]}
    all_ = [talk("a", "Zaun?"), talk("b", "Bombe?"), talk("c", "Gerade eben?", ago=5)]
    s = Summaries(tmp_path / "s.json", sum_up, lambda: all_)
    s.work()
    s.work()
    assert (s.get("a"), s.get("b"), s.get("c"), len(asked)) == ("Zaun streichen, am besten im März", "", "", 2)
    all_[0] = talk("a", "Zaun?", "Und wann?")
    s.work()
    assert len(asked) == 3 and "Und wann?" in asked[-1]
    assert Summaries(tmp_path / "s.json", sum_up, list).get("a")
    del all_[0]
    s.work()
    assert not s.get("a") and not json.loads((tmp_path / "s.json").read_text())


def test_kids_mode_whoever_speaks(world):
    w = world(VOICE_KIDS="off")
    api = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    w.pipeline.submit = w.pipeline.process
    out = api.post("/api/kids/ask?wait=0", data={"text": "Was ist ein Vulkan?", "about": "meetings:1", "can": "4", "does": "open.meetings"}).json()
    job = w.jobs.load(out["id"])
    assert (job["who"], w.calls[-1][0], job.get("about"), job.get("can")) == ("kids", "kids", None, None)
    w.jobs.update(out["id"], created="2026-12-01T10:00:00+00:00")
    w.kids.memory.older = out["id"]
    w.voice = (0.9, 3.0)   # clearly the owner
    api.post("/api/kids/ask?wait=0", files={"audio": ("q.wav", b"RIFF", "audio/wav")})
    assert w.calls[-1][0] == "kids" and not w.server.kids_switch.on()
    api.post("/api/ask?wait=0", files={"audio": ("q.wav", b"RIFF", "audio/wav")})
    assert w.calls[-1][0] == "owner", "only there"
    kids, own = (api.get(f"/api/{p}conversations").json()["conversations"] for p in ("kids/", ""))
    assert [(c["title"], c["n"], c["on"]) for c in kids] == [("Was ist ein Vulkan?", 2, True)] and [c["title"] for c in own] == ["Wie spät ist es?"]
    assert api.get(f"/api/conversations/{kids[0]['id']}").status_code == 404, "never among those of the owner"
    w.kids.memory.reset()
    assert api.post(f"/api/kids/conversations/{kids[0]['id']}/continue").json() == {"ok": True} and w.kids.memory.history()[0][0] == "Was ist ein Vulkan?"
    w.kids.brain.is_ready = False
    assert api.post("/api/kids/ask", data={"text": "?"}).status_code == 409
