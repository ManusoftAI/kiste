"""Recordings the box sends late, after it was offline: one question, one answer, and nothing that holds it up."""
import threading
import time
import uuid
from concurrent.futures import ThreadPoolExecutor

import pytest

from kiste import pipeline
from kiste.contracts import BrainError
from kiste.lang import de

KIDS, REJECT = {"who": "kids"}, {"who": "reject"}


@pytest.fixture(autouse=True)
def quick(monkeypatch):
    monkeypatch.setattr(pipeline, "GATHER_S", 0.3)


def late(w, text, minutes=30, **fields):
    """Saved on the way. `text` "" = the speech recognition finds nothing."""
    words = {"transcript": text} if text else {"input": "input.wav"}
    i = w.new_job(**{"recorded_at": int(time.time()) - minutes * 60, "device": "a", "who": "owner", **words, **fields})
    (w.jobs.dir(i) / "input.wav").write_bytes(b"a")
    return i


def run(w, *ids):
    w.heard = ""
    for i in ids:
        w.pipeline.queue.put(i)
    threading.Thread(target=w.pipeline.work, daemon=True).start()
    w.pipeline.queue.join()
    return [w.jobs.load(i) for i in ids]


def test_one_answer_for_all(w):
    a, b = run(w, late(w, "Einkauf planen", 40), late(w, "Zwei Rezepte", 20))
    (_who, prompt), = w.calls
    assert prompt.index("Einkauf planen") < prompt.index("Zwei Rezepte") and "2 Nachrichten" in prompt
    assert a["answer"] == "Es ist drei Uhr." and a["parts"] and a["status"] == "done"
    assert (b["status"], b["answer"], b["answered_in"], b.get("audio")) == ("done", "", a["id"], None)
    assert [a["tries"], b["tries"]] == [1, 1]


@pytest.mark.parametrize("who", [{}, KIDS, REJECT, {"who": "unclear"}])
def test_not_understood_is_one_sentence_at_the_end(w, who):
    a, b, c = run(w, late(w, "", 40, **who), late(w, "Zwei Rezepte", 30), late(w, "", 20, **who))
    assert b["answer"].startswith("Es ist drei Uhr. Zwei Aufnahmen von ") and b["answer"].endswith("konnte ich nicht verstehen.")
    assert w.spoken == [t for t in w.spoken if "Stimme" not in t and "nicht verstanden" not in t]
    assert a["answered_in"] == c["answered_in"] == b["id"] and a["answer"] == c["answer"] == "" and len(w.calls) == 1


def test_only_not_understood(w):
    a, b = run(w, late(w, "", 40, **KIDS), late(w, "", 40, **KIDS))
    assert a["answer"].startswith("Zwei Aufnahmen von ") and a["audio"] and b["answer"] == "" and not w.calls


def test_recording_of_another_voice_is_deleted(w):
    ids = [late(w, "", **KIDS), late(w, "", **REJECT), late(w, "Frage")]
    run(w, *ids)
    assert [(w.jobs.dir(i) / "input.wav").exists() for i in ids] == [False, False, True]


def test_child_gets_its_own_answer_and_the_owner_does_not_see_it(w):
    a, b, c = run(w, late(w, "Einkauf planen", 40), late(w, "Warum ist der Himmel blau?", 30, **KIDS), late(w, "Rezepte", 20))
    assert [who for who, _ in w.calls] == ["kids", "owner"] and "Himmel" not in w.calls[1][1] and "Einkauf" not in w.calls[0][1]
    assert b["answer"] and "answered_in" not in b and c["answered_in"] == a["id"]


def test_command_stays_a_command(w):
    a, b, c, d = run(w, late(w, "Einkauf planen", 40), late(w, "Neues Gespräch", 30), late(w, "Rezepte", 20), late(w, "Garten", 10))
    assert b["answer"] == de.NEW_CONVERSATION and "answered_in" not in b and d["answered_in"] == c["id"] and a["answer"]
    assert ["Einkauf" in p for _, p in w.calls] == [True, False] and w.turns[1].session is None


def test_question_of_somebody_who_waits_is_not_gathered(w, monkeypatch):
    monkeypatch.setattr(pipeline, "GATHER_S", 30)
    start = time.monotonic()
    a, b = run(w, late(w, "Einkauf planen"), late(w, "Wie spät ist es?", minutes=0))
    assert time.monotonic() - start < 10 and len(w.calls) == 2 and a["answer"] and b["answer"]
    assert "offline" in w.calls[0][1] and w.calls[1][1] == "Wie spät ist es?"


def test_other_box_has_its_own_answer(w):
    a, b = run(w, late(w, "Einkauf planen"), late(w, "Rezepte", device="b"))
    assert a["answer"] and b["answer"] and len(w.calls) == 2


def test_waiting_at_the_server_is_not_being_offline(w):
    a = late(w, "Wie spät ist es?", minutes=1)
    w.jobs.update(a, created="2026-01-31T18:00:00+00:00", recorded_at=1769882360)   # 40 s before it arrived, long ago
    run(w, a)
    assert w.calls == [("owner", "Wie spät ist es?")]


def test_failure_is_said_once_with_what_was_missed(w):
    w.error, w.answer = BrainError("limit", "weg"), []
    a, b, c = run(w, late(w, "Einkauf", 40), late(w, "Buch", 30), late(w, "", 20))
    assert a["status"] == "error" and a["error"].startswith(de.LIMIT) and "nicht verstehen" in a["error"]
    assert b["answered_in"] == c["answered_in"] == a["id"]


def test_broken_recording_does_not_take_the_others_along(w, monkeypatch):
    monkeypatch.setattr(w.pipeline, "_listen", lambda job: 1 / 0)
    a, b = run(w, late(w, "", 40), late(w, "Rezepte", 20))
    assert "Rezepte" in w.calls[0][1] and a["answered_in"] == b["id"] and "nicht verstehen" in b["answer"]


def test_short_one_stays_marked_as_not_checked(w):
    run(w, late(w, "Alles löschen", 40), late(w, "Ja", 30, who="short"))
    line = next(x for x in w.calls[0][1].splitlines() if x.endswith("Ja"))
    assert "nicht geprüft" in line and w.calls[0][1].count("nicht geprüft") == 1


def test_restart_loses_none(w):
    ids = [late(w, "Einkauf", 40, tries=1), late(w, "Buch", 30, tries=3), late(w, "Garten", 20)]
    w.pipeline.start()
    w.pipeline.queue.join()
    a, b, c = (w.jobs.load(i) for i in ids)
    assert b["status"] == "error" and a["tries"] == 2 and c["answered_in"] == a["id"] and "Garten" in w.calls[0][1]


def test_uploads_one_after_the_other(w):
    """As the box does it: the next upload begins when the one before is stored."""
    from fastapi.testclient import TestClient
    from kiste.api import create_app
    threading.Thread(target=w.pipeline.work, daemon=True).start()
    c = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    ids = [str(uuid.uuid4()) for _ in range(3)]
    for i in ids:
        r = c.post("/api/ask?wait=0", data={"id": i, "source": "box", "device": "a", "recorded_at": int(time.time()) - 900},
                   files={"audio": ("a.wav", b"RIFF", "audio/wav")})
        assert r.json()["who"] == "owner" and not r.json()["done"]
        time.sleep(0.1)
    with ThreadPoolExecutor(3) as pool:
        jobs = list(pool.map(lambda i: c.get(f"/api/jobs/{i}?wait=10").json(), ids))
    assert len(w.calls) == 1 and [j.get("answered_in") for j in jobs] == [None, ids[0], ids[0]]
    n = c.get(f"/api/jobs/{ids[1]}/next?after=0&wait=5").json()
    assert (n["ready"], n["more"], n["text"], n["url"]) == ("no", "no", "", ""), "the box goes on without a sound"


def test_reminder_that_was_misheard():
    assert "Erinnere mich" in de.owner_prompt("Alex", True)
