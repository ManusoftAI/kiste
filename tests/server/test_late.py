"""Recordings the box sends late, after it was offline: one question, one answer, and nothing that holds it up."""
import threading
import time
import uuid
from concurrent.futures import ThreadPoolExecutor

import pytest

from kiste import pipeline
from kiste.contracts import BrainError, Say
from kiste.lang import de, en
from test_follow_ups import until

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


# ------------------------------------------------------------------ "they have arrived, I will be back in 8 minutes"

@pytest.fixture
def box(w):
    from fastapi.testclient import TestClient
    from kiste.api import create_app
    c = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    return lambda device="a": c.post("/api/box/arrived", params={"device": device})


def test_arrived_says_how_many_and_how_long(w, box):
    for n in range(24):
        late(w, f"Idee {n}")
    r = box().json()
    assert r["recordings"] == 24 and 340 <= r["seconds"] <= 440   # measured on 2026-12-28: known after 382 s
    assert r["text"] == "24 Aufnahmen sind angekommen. Ich melde mich in etwa 7 Minuten."
    job = w.jobs.load(r["job"])
    assert (job["status"], job["answer"]) == ("done", r["text"]) and (w.jobs.dir(r["job"]) / job["audio"]).exists()
    assert not w.calls, "costs no question"


def test_arrived_is_played_like_an_answer(w, box):
    from fastapi.testclient import TestClient
    from kiste.api import create_app
    late(w, "Einkauf"), late(w, "Rezepte")
    r = box().json()
    c = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    n = c.get(f"/api/jobs/{r['job']}/next?after=0&wait=0").json()
    assert (n["ready"], n["more"], n["text"]) == ("yes", "no", r["text"])
    assert c.get(n["url"], params={"format": "mp3"}).headers["content-type"] == "audio/mpeg"
    listed = {j["id"]: j["source"] for j in c.get("/api/jobs?brief=1&device=a").json()}
    assert listed[r["job"]] != "box", "the box would take it for a missed answer and say it again"


@pytest.mark.parametrize("others", [
    [], [dict(minutes=1)], [dict(device="b")], [dict(status="done")], [dict(source="phone")]],
    ids=["single", "just now", "other box", "finished", "phone"])
def test_arrived_only_with_several_that_wait(w, box, others):
    late(w, "Einkauf")
    for fields in others:
        late(w, "Rezepte", **fields)
    assert box().json() == {"recordings": 1} and not w.spoken


def test_arrived_needs_the_token(w):
    from fastapi.testclient import TestClient
    from kiste.api import create_app
    assert TestClient(create_app(w.server)).post("/api/box/arrived").status_code == 401


def test_arrived_without_a_voice_still_tells_the_time(w, box):
    """The box stays awake for it, even if it cannot say why."""
    late(w, "Einkauf"), late(w, "Rezepte")
    w.mute = ("angekommen",)
    r = box()
    assert r.status_code == 200 and r.json()["recordings"] == 2 and r.json()["seconds"] > 0 and "job" not in r.json()


def test_time_is_learned_from_what_it_took(tmp_path):
    from kiste.arrivals import Arrivals

    def new():
        return Arrivals(None, None, de, tmp_path / "late-times.json")
    a, usual = new(), new().seconds(10)
    a.learn(10, usual * 3)
    assert a.seconds(10) < usual * 3, "one slow answer is no reason to believe it"
    for _ in range(4):
        a.learn(5, a.model(5) * 3)
    assert a.seconds(10) == pytest.approx(usual * 3, rel=0.01) == new().seconds(10), "also after a restart"
    for _ in range(9):
        a.learn(2, 100000)
    assert a.seconds(2) <= a.model(2) * 6
    (tmp_path / "late-times.json").write_text("{broken")
    assert new().seconds(10) == usual


def test_pipeline_reports_how_long_it_took(w):
    took = []
    w.pipeline.took = lambda n, seconds: took.append((n, seconds))
    run(w, late(w, "Einkauf", 40), late(w, "Rezepte", 20))
    assert [n for n, _ in took] == [2] and 0.3 <= took[0][1] < 20
    run(w, late(w, "Allein"))
    w.error, w.answer = BrainError("limit", "weg"), []
    run(w, late(w, "Einkauf", 40), late(w, "Rezepte", 20))
    assert len(took) == 1, "a single one and a failure say nothing about the time"


@pytest.mark.parametrize("lang,one,many", [
    (de, "3 Aufnahmen sind angekommen. Ich melde mich in etwa einer Minute.", "in etwa 5 Minuten."),
    (en, "3 recordings have arrived. I will get back to you in about a minute.", "in about 5 minutes.")], ids=["de", "en"])
def test_arrived_in_words(lang, one, many):
    assert lang.recordings_arrived(3, 1) == one and lang.recordings_arrived(12, 5).endswith(many)


def test_brief_list_names_the_one_with_the_answer(w):
    """Those without an answer of their own must not count as "answers are waiting" on the box."""
    from fastapi.testclient import TestClient
    from kiste.api import create_app
    a, b = run(w, late(w, "Einkauf planen", 40), late(w, "Zwei Rezepte", 20))
    c = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    jobs = {j["id"]: j for j in c.get("/api/jobs?brief=1&device=a").json()}
    assert jobs[b["id"]]["answered_in"] == a["id"] and "answered_in" not in jobs[a["id"]]
    assert not {"timings", "speaker", "session_id"} & set(jobs[a["id"]]), "small: the box reads 40 of them"


def test_can_be_read_out_before_all_of_it_is_voiced(w, monkeypatch):
    """What the model says while it works must not count: after it, minutes can pass until there is an answer."""
    from fastapi.testclient import TestClient
    from kiste.api import create_app
    c = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    thinks, voices = threading.Event(), threading.Event()
    wav, ask = w.pipeline.voice.wav, w.owner.brain.ask

    def slowly(text, path):
        if "Viertens" in text:
            assert voices.wait(10)
        return wav(text, path)

    def working(turn):
        yield Say("Ich sehe in den Notizen nach.")
        yield Say("Gleich habe ich alles.")
        assert thinks.wait(10)
        w.answer = ["Erstens geht das alles heute noch. Zweitens ist genug Zeit da. " + "Drittens ist auch das kein Problem. " * 6
                    + "Viertens kommt der Rest."]
        yield from ask(turn)
    monkeypatch.setattr(w.pipeline.voice, "wav", slowly)
    monkeypatch.setattr(w.owner.brain, "ask", working)
    took = []
    w.pipeline.took = lambda n, seconds: took.append(seconds)
    a, b = late(w, "Einkauf planen", 40), late(w, "Zwei Rezepte", 20)
    t = threading.Thread(target=run, args=(w, a, b))
    began = time.monotonic()
    t.start()

    def state(i):
        return c.get(f"/api/jobs/{i}").json()

    def listed(i):
        return {j["id"]: j for j in c.get("/api/jobs?brief=1&device=a").json()}[i]["readable"]
    until(lambda: state(a)["parts"] == 2)
    assert not state(a)["readable"] and not listed(a), "it is still being worked on"
    thinks.set()
    until(lambda: state(a)["readable"])
    heard, now = time.monotonic() - began, state(a)
    assert listed(a)
    assert not now["done"] and now["answer"].endswith("Viertens kommt der Rest.") and not state(b)["readable"], "the text is complete"
    voices.set()
    t.join(10)
    assert state(a)["done"] and state(a)["readable"] and state(b)["answered_in"] == a
    assert took[0] <= heard, "learned is the time until it can be heard"


def test_reminder_that_was_misheard():
    assert "Erinnere mich" in de.owner_prompt("Alex", True)
