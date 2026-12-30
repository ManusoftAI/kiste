"""Speech that becomes text in another program: corrected, but never answered, and only the text is kept, for some days."""
import json
import threading
import time
from types import SimpleNamespace

import pytest
from fastapi.testclient import TestClient

from kiste import dictation
from kiste.adapters.brain import claude_code
from kiste.api import create_app
from kiste.contracts import BrainError, Capabilities, Done, Say
from kiste.lang import de, en
from kiste.server import Server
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
    out = dictate(quick)
    assert out.pop("id") and out == {"text": RIGHT, "heard": HEARD, "corrected": True, "enter": False, "change": ""}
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
    out = dictate(quick)
    assert (out["text"], out["heard"], out["corrected"]) == (HEARD, HEARD, False)


def test_too_slow(dictate, monkeypatch):
    monkeypatch.setattr(dictation, "SECONDS", 0.1)
    began = time.monotonic()
    assert dictate(Quick(RIGHT, wait=1.5))["text"] == HEARD and time.monotonic() - began < 1.2


def test_literally(dictate):
    quick = Quick(RIGHT)
    assert dictate(quick, literal="1")["text"] == HEARD and not quick.started.is_set()


def test_nothing_said(dictate, w):
    w.heard, quick = " ", Quick(RIGHT)
    assert dictate(quick) == {"text": "", "heard": "", "corrected": False, "enter": False, "change": ""}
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


def test_another_brain_corrects(tmp_path):
    def brain(**env):
        s = Settings({"KISTE_DATA": str(tmp_path), "KISTE_CONFIG": str(tmp_path), "KISTE_OPENAI_COMPATIBLE_KEY": "secret", "KISTE_OPENAI_COMPATIBLE_MODEL": "large", **env})
        return Server._corrector(SimpleNamespace(settings=s, owner=SimpleNamespace(brain="the one that answers")))
    assert brain() == "the one that answers"
    same = brain(KISTE_DICTATION_BRAIN="openai-compatible")
    assert (same.model, same.key, same.url.hostname) == ("large", "secret", "api.openai.com")
    own = brain(KISTE_DICTATION_BRAIN="openai-compatible", KISTE_DICTATION_MODEL="small", KISTE_DICTATION_URL="http://127.0.0.1:1234/v1")
    assert (own.model, own.key, own.url.port) == ("small", "", 1234), "the key belongs to the other address"
    assert brain(KISTE_DICTATION_BRAIN="openai-compatible", KISTE_DICTATION_URL="http://a/v1", KISTE_DICTATION_KEY="k").key == "k"


# ------------------------------------------------------------------ about what stands there already

OLD = "Hallo Anna, das Screen ist fertig. Bis Dienstag."
Place = dictation.Place


@pytest.mark.parametrize("says,place,text,change", [
    ("CHANGE\nHallo Anna, der Screen ist fertig. Bis Dienstag.", Place(before=OLD), "Hallo Anna, der Screen ist fertig. Bis Dienstag.", "change"),
    ("DELETE", Place(before=OLD), "", "delete"), ("UNDO", Place(before=OLD, undo=True), "", "undo"), ("UNDO", Place(undo=True), "", "undo"),
    (f"TEXT\n{RIGHT}", Place(before=OLD), RIGHT, ""), (RIGHT, Place(before=OLD), RIGHT, ""),
    ("DELETE", Place(undo=True), HEARD, ""), ("CHANGE", Place(before=OLD), HEARD, ""), ("CHANGE\nWas denn?", Place(undo=True), HEARD, ""),
    (f"DELETE\n{OLD}", Place(before=OLD), HEARD, ""), ("TEXT\nDas Wetter wird schön, mit wenig Wind aus dem Süden.", Place(before=OLD), HEARD, ""),
    ("der Screen", Place(marked="das Screen", before=OLD), "der Screen", "change"), ("<nothing/>", Place(marked="das Screen"), "", "delete"),
    ("", Place(marked="das Screen"), "", "failed")])
def test_text_or_change(says, place, text, change):
    out = dictation.Dictation(lambda _: HEARD, Quick(says)).write(None, place=lambda: place)
    assert (out["text"], out["change"]) == (text, change)


def test_the_brain_sees_what_it_is_about():
    quick = Quick("x")
    d = dictation.Dictation(lambda _: HEARD, quick, writing=lambda target, system: (f"{target} on {system}", False))
    d.write(None, place=lambda: Place(marked="das Screen", before=OLD, target="nano", system="mac"))
    assert quick.texts[0][0].startswith("<marked>\ndas Screen\n</marked>\n<dictation>") and OLD not in quick.texts[0][0]
    assert "nano on mac" in quick.instructions and dictation.MARKED in quick.instructions and dictation.AFTER_A_TEXT not in quick.instructions
    d.write(None, place=lambda: Place())
    assert quick.texts[1][0].startswith("<dictation>") and dictation.AFTER_A_TEXT not in quick.instructions
    d.write(None, place=lambda: Place(before="x" * 5000))
    assert quick.texts[2][0].startswith("<dictation>"), "too long to be written out again"


@pytest.mark.parametrize("place", [lambda: None, lambda: 1 / 0])
def test_nobody_knows_where_it_goes(place):
    assert dictation.Dictation(lambda _: HEARD, Quick(RIGHT)).write(None, place=place)["text"] == RIGHT


def test_what_is_marked_stays_if_the_brain_fails():
    """"Shorter" must not take the place of the whole text."""
    for quick in (Quick(error=BrainError("limit")), Quick("never")):
        marked = "x" * 5000 if not quick.error else "Text."
        out = dictation.Dictation(lambda _: "Kürzer.", quick).write(None, place=lambda: Place(marked=marked))
        assert (out["text"], out["change"]) == ("", "failed")
    off = dictation.Dictation(lambda _: HEARD, Quick(RIGHT), change=False).write(None, place=lambda: Place(marked="Text."))
    assert (off["text"], off["change"]) == (RIGHT, "")


def test_a_target_may_allow_other_words():
    says = "Dear customer, we are sorry to hear that."
    for free, text in ((True, says), (False, HEARD)):
        assert dictation.Dictation(lambda _: HEARD, Quick(says), writing=lambda *_: ("Always English.", free)).write(None, place=lambda: Place(target="x"))["text"] == text


def test_the_app_says_first_what_is_there(dictate, w):
    api = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    key = api.post("/api/place", json={"marked": "das Screen", "target": "slack", "system": "mac", "undo": 1}).json()["id"]
    quick = w.server.dictation.quick = Quick("der Screen")
    for _ in range(2):   # sent again, the answer was lost
        out = api.post("/api/dictate", params={"place": key}, content=b"RIFF", headers={"Content-Type": "audio/wav"}).json()
        assert out["change"] == "change" and out["text"] == "der Screen"
    assert "#general" in quick.instructions
    assert dictate(Quick(RIGHT), place="gone")["text"] == RIGHT
    assert api.post("/api/place", content=b"[]").status_code == 400 and TestClient(create_app(w.server)).post("/api/place", json={}).status_code == 401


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


# ------------------------------------------------------------------ "Dictate ..." instead of a question

@pytest.mark.parametrize("lang,yes,no", [
    (de, ["Diktiere Ich brauche Milch.", "Kiste, diktiere: ich brauche Milch.", "Diktat. Ich brauche Milch.", "Diktieren, ich brauche Milch.",
          "Diktier bitte ich brauche Milch."],
     ["Diktiere mir das Rezept.", "Diktat ist ein altes Wort.", "Die Diktierfunktion geht nicht.", "Diktieren geht nicht.", "Diktat geht nicht.",
      "Kannst du diktieren?", "Diktate sind schwer."]),
    (en, ["Dictate I need milk.", "Kiste, please dictate: I need milk.", "Take a dictation. I need milk.", "Dictation, I need milk."],
     ["Dictate me the recipe.", "Dictation is hard.", "Dictation doesn't work.", "Can you dictate?"])], ids=["de", "en"])
def test_what_begins_a_dictation(lang, yes, no):
    assert not [t for t in yes if not lang.DICTATE.match(t)] and not [t for t in no if lang.DICTATE.match(t)]


def test_said_like_a_question(w):
    w.server.dictation.quick, w.heard = Quick("Ich brauche Milch."), "Kiste, diktiere ich brauche Milsch."
    api = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    job = w.ask(source="desktop", inserts="1")
    assert (job["status"], job["answer"], job["transcript"]) == ("done", "", ""), "the text goes with the dictations after some days"
    assert w.server.texts.get(job["id"]) == "Ich brauche Milch."
    assert not w.calls and not w.spoken and not list(w.jobs.dir(job["id"]).glob("input*")), "nobody is asked, and the recording is gone"
    out = api.get(f"/api/jobs/{job['id']}/next").json()
    assert (out["dictated"], out["more"], out["ready"]) == ("Ich brauche Milch.", "no", "no")


@pytest.mark.parametrize("fields", [{}, {"inserts": "1", "about": "meetings:x"}])
def test_a_question_where_nothing_can_be_inserted(w, fields):
    w.heard = "Diktiere ich brauche Milch."
    assert "dictated" not in w.ask(source="kitchen", **fields)


def test_said_like_a_question_literally_or_without_text(w):
    w.server.dictation.quick, w.heard = Quick("Nein."), "Diktiere, äh, ich brauche Milch."
    assert w.server.texts.get(w.ask(source="desktop", inserts="literal")["id"]) == "Äh, ich brauche Milch."
    w.heard = "Diktiere."
    job = w.ask(source="desktop", inserts="1")
    assert "dictated" not in job and job["answer"] == de.DICTATE_EMPTY


@pytest.mark.parametrize("lang,yes,no", [
    (de, ["Bis morgen. Enter.", "Bis morgen, Enter", "Bis morgen Return", "Bis morgen. Eingabetaste!", "Komm doch mit. Enter."],
     ["Bestätige mit Enter.", "Drück auf Enter.", "Drücke Enter", "Enter ist eine Taste.", "Das Center", "Der Re-Enter", "Enter.", "Bis morgen."]),
    (en, ["See you tomorrow. Enter.", "See you, return"], ["Confirm with Enter.", "Then press enter", "Many happy returns", "Point of no return.", "Return."])],
    ids=["de", "en"])
def test_enter_only_as_the_very_last_word(lang, yes, no):
    assert not [t for t in yes if not dictation.without_enter(t, lang.ENTER)[1]]
    assert not [t for t in no if dictation.without_enter(t, lang.ENTER) != (t, False)]


def test_the_brain_does_not_see_the_enter(dictate, w):
    w.heard, quick = "Bis morgen, Enter.", Quick("Bis morgen.")
    out = dictate(quick)
    assert (out["text"], out["heard"], out["enter"]) == ("Bis morgen.", "Bis morgen, Enter.", True) and "Enter" not in quick.texts[0][0]


def test_enter_after_a_text_said_like_a_question(w):
    api = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    w.heard = "Diktiere ich brauche Milch. Enter."
    out = api.get(f"/api/jobs/{w.ask(source='desktop', inserts='literal')['id']}/next").json()
    assert (out["dictated"], out["enter"]) == ("Ich brauche Milch.", True)


def test_a_child_cannot_dictate(w):
    w.heard = "Diktiere ich brauche Milch."
    assert "dictated" not in w.ask(source="desktop", inserts="1", who="kids")


# ------------------------------------------------------------------ to read again

KEY = "11111111-2222-3333-4444-555555555555"


def test_the_last_ones_can_be_read_again(dictate, w):
    api = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    assert dictate(Quick(RIGHT), id=KEY, device="mac")["id"] == KEY
    dictate(Quick(RIGHT), id=KEY, device="mac")   # sent again, the answer was lost
    w.server.texts.add("Und noch einer.")
    out = api.get("/api/dictations").json()
    assert out["days"] == 7 and {d["text"] for d in out["dictations"]} == {RIGHT, "Und noch einer."} and len(out["dictations"]) == 2
    assert api.get("/api/dictations", params={"chars": 5, "limit": 1}).json()["dictations"][0]["text"][5:] == "…"
    assert api.get(f"/api/dictations/{KEY}").json()["text"] == next(d["text"] for d in out["dictations"] if d["id"] == KEY) and api.get("/api/dictations/nope").status_code == 404
    assert api.delete(f"/api/dictations/{KEY}").status_code == 200 and api.delete(f"/api/dictations/{KEY}").status_code == 404
    assert [d["text"] for d in api.get("/api/dictations").json()["dictations"]] == ["Und noch einer."]
    assert TestClient(create_app(w.server)).get("/api/dictations").status_code == 401


def test_deleted_after_some_days(tmp_path, monkeypatch):
    texts, never = dictation.Texts(tmp_path / "a"), dictation.Texts(tmp_path / "b", 0)
    texts.add("Alt.", KEY)
    never.add("Geheim.", KEY)
    assert never.all() == [] and never.get(KEY) == "Geheim.", "only until it has been handed over"
    now = time.time()
    monkeypatch.setattr(dictation.time, "time", lambda: now + 6.9 * 86400)
    assert len(texts.all()) == 1 and never.all() == [] and never.get(KEY) == ""
    monkeypatch.setattr(dictation.time, "time", lambda: now + 7.1 * 86400)
    assert texts.all() == [] and not list((tmp_path / "a").iterdir())


@pytest.mark.parametrize("key", ["../../x", "..", "x" * 36])
def test_no_way_out_of_the_folder(tmp_path, key):
    texts = dictation.Texts(tmp_path)
    assert texts.get(key) == "" and not texts.delete(key) and texts.add("A.", key) != key
