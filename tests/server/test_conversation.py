"""The owner's conversation: notes to the model, new conversation, errors, splitting the answer."""
import json
import stat
import threading
import time

import pytest

from kiste import speech
from kiste.adapters.brain import _claude
from kiste.contracts import BrainError, Done, Say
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
