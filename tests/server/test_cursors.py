"""Dictated to the box, written on the computer: only for the owner, only now, only once."""
import threading
import time

import pytest
from fastapi.testclient import TestClient

from kiste import cursors
from kiste.api import create_app
from kiste.contracts import Say
from kiste.cursors import Cursors
from kiste.lang import de, en

KEY = "11111111-2222-3333-4444-555555555555"


class Computer(threading.Thread):
    """What the app does. `takes`: it answers, `writes`: the program had a field for the text."""

    def __init__(self, seats: Cursors, device="mac", idle=1.0, takes=True, writes=True):
        super().__init__(daemon=True)
        self.seats, self.device, self.idle, self.takes, self.writes, self.got, self.enter = seats, device, idle, takes, writes, [], []
        self.start()
        end = time.monotonic() + 2
        while not any(s.device == device for s in seats._seats) and time.monotonic() < end:
            time.sleep(0.005)

    def run(self):
        key = self.seats.wait(self.device, self.idle, 3).key
        if key and self.takes:
            offer = self.seats.take(key)
            self.got.append(offer.text)
            self.enter.append(offer.enter)
            self.seats.written(key, self.writes)


@pytest.fixture(autouse=True)
def fast(monkeypatch):
    for name in ("TAKEN_S", "WRITTEN_S", "BETWEEN_S", "LOOKED_S"):
        monkeypatch.setattr(cursors, name, 0.2)


def test_written_where_the_owner_sits():
    seats = Cursors()
    old, new = Computer(seats, "old", idle=500), Computer(seats, "new", idle=3)
    assert seats.insert(KEY, "Hallo Anna.", "box") == "new" and new.got == ["Hallo Anna."] and not old.got
    assert seats.insert(KEY, "Hallo Anna.", "box") == "new" and not old.got, "sent again, because the box did not get the answer"


@pytest.mark.parametrize("how", [{"takes": False}, {"writes": False}, {"idle": cursors.IDLE_MAX_S + 1}, {"device": "box"}])
def test_nobody_writes_it(how):
    seats = Cursors()
    Computer(seats, **how)
    assert seats.insert(KEY, "Hallo.", "box") == ""


def test_a_computer_that_wakes_up_later_gets_nothing():
    seats = Cursors()
    Computer(seats, takes=False)
    assert seats.insert(KEY, "Geheim.", "box") == "" and seats.take(KEY) is None


def test_only_one_can_take_it():
    seats, got = Cursors(), []
    Computer(seats, takes=False)
    t = threading.Thread(target=lambda: got.append(seats.insert(KEY, "Hallo.", "box")))
    t.start()
    time.sleep(0.05)
    assert seats.take(KEY).text == "Hallo." and seats.take(KEY) is None
    seats.written(KEY, True)
    t.join()
    assert got == ["mac"]


def test_between_two_calls_it_is_still_there():
    seats = Cursors()
    assert not seats.ready("box") and seats.wait("mac", 0, 0).key == ""
    assert seats.ready("box") and not seats.ready("mac")
    threading.Timer(0.05, Computer, (seats,)).start()
    assert seats.insert(KEY, "Hallo.", "box") == "mac"


def test_which_one_is_shown():
    seats = Cursors()
    assert seats.name("box") == ""
    Computer(seats, "old", idle=500), Computer(seats, "mac", idle=3)
    assert seats.name("box") == "mac"


# ------------------------------------------------------------------ the server around it

@pytest.fixture
def api(w):
    w.server.dictation.quick = None
    return TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})


def dictated(api, **params):
    r = api.post("/api/dictate", params={"id": KEY, "device": "box1", **params}, content=b"RIFF", headers={"Content-Type": "audio/wav"})
    return r.json()


@pytest.mark.parametrize("owner", [True, False])
def test_only_what_the_owner_says(api, w, monkeypatch, owner):
    monkeypatch.setattr(w.server.voices, "is_owner", lambda recording: owner and recording.exists())
    w.heard = "Hallo Anna."
    mac = Computer(w.server.cursors)
    out = dictated(api, insert="1")
    assert (out["inserted"], mac.got) == (("mac", ["Hallo Anna."]) if owner else ("", []))
    assert w.server.texts.get(KEY) == "Hallo Anna.", "it is with the dictations in any case"


def test_only_if_the_device_asks_for_it(api, w):
    w.heard = "Hallo."
    mac = Computer(w.server.cursors)
    assert "inserted" not in dictated(api) and not mac.got


def test_one_from_before_again(api, w):
    """Chosen on the box: every tap writes it once more, and it stays with the dictations."""
    w.server.texts.add("Hallo Anna.", KEY, "box1")
    assert api.post(f"/api/dictations/{KEY}/insert", params={"device": "box1"}).json() == {"inserted": ""}, "no computer there"
    for _ in range(2):
        mac = Computer(w.server.cursors)
        assert api.post(f"/api/dictations/{KEY}/insert", params={"device": "box1"}).json() == {"inserted": "mac"}
        assert mac.got == ["Hallo Anna."]
    assert w.server.texts.get(KEY) and api.post("/api/dictations/gone/insert").status_code == 404


@pytest.mark.parametrize("said,text,enter", [("Hallo Anna, bis morgen. Enter.", "Hallo Anna, bis morgen.", True), ("Hallo Anna.", "Hallo Anna.", False)])
def test_enter_is_pressed_on_the_computer(api, w, said, text, enter):
    w.heard = said
    mac = Computer(w.server.cursors)
    out = dictated(api, insert="1")
    assert (out["text"], out["enter"], mac.got, mac.enter) == (text, enter, [text], [enter])
    mac = Computer(w.server.cursors)
    api.post(f"/api/dictations/{KEY}/insert")
    assert mac.got == [text] and mac.enter == [False], "whoever looks for an old one again does not want to send it"


def test_the_calls_of_the_app(api, w):
    w.heard, got = "Hallo.", {}

    def app():
        nonlocal got
        key = got["key"] = api.get("/api/cursor", params={"device": "mac", "idle": 2, "wait": 3}).json()["id"]
        got |= api.post(f"/api/cursor/{key}").json()
        got["again"] = api.post(f"/api/cursor/{key}").status_code
        api.post(f"/api/cursor/{key}/done", params={"ok": "1"})
    t = threading.Thread(target=app)
    t.start()
    while not w.server.cursors.ready():
        time.sleep(0.005)
    assert api.get("/api/box/cursor", params={"device": "box1"}).json()["name"] == "Mac"
    assert dictated(api, insert="1")["inserted"] == "mac"
    t.join()
    assert got == {"key": KEY, "text": "Hallo.", "enter": False, "again": 410}
    assert api.get("/api/cursor", params={"wait": 0}).json() == {"id": ""}


@pytest.mark.parametrize("computer", [True, False])
def test_said_to_the_box_like_a_question(w, computer):
    """Any box that has a list of the dictations: it says what has become of it."""
    w.server.dictation.quick, w.heard = None, "Diktiere hallo Anna."
    mac = Computer(w.server.cursors) if computer else None
    job = w.ask(source="box", can=4, device="box1")
    assert w.server.texts.get(job["id"]) == "Hallo Anna." and not w.calls and not job.get("transcript")
    assert job["answer"] == (de.DICTATE_INSERTED if computer else de.DICTATE_KEPT) and "dictated" not in job
    assert not computer or mac.got == ["Hallo Anna."]


# ------------------------------------------------------------------ the owner chooses the computer

def test_the_chosen_one_gets_it_and_no_other():
    seats = Cursors()
    mac, windows = Computer(seats, "mac", idle=1), Computer(seats, "windows", idle=cursors.IDLE_MAX_S + 1)
    seats.choose("box", "windows")
    assert (seats.name("box"), seats.names("box"), seats.name("kitchen")) == ("windows", ["mac", "windows"], "mac")
    assert seats.insert(KEY, "Hallo.", "box") == "windows" and not mac.got, "even if nobody has touched it for long"
    windows.join()
    time.sleep(cursors.BETWEEN_S + 0.05)
    assert seats.insert("2", "Geheim.", "box") == "" and not mac.got and not seats.ready("box"), "it is gone: never on the other one"
    seats.choose("box", "")
    assert seats.insert("3", "Hallo.", "box") == "mac"


def test_a_choice_stays_as_long_as_it_is_used(monkeypatch, tmp_path):
    now = [1000.0]
    monkeypatch.setattr(cursors.time, "time", lambda: now[0])
    file = tmp_path / "cursors.json"
    seats = Cursors(file)
    seats.choose("box", "windows")
    now[0] += cursors.CHOSEN_S - 1
    seats.insert(KEY, "Hallo.", "box")
    now[0] += cursors.CHOSEN_S - 1
    assert Cursors(file).chosen("box") == "windows", "also after a restart of the server"
    now[0] += 60
    assert not seats.ready("box") and seats._chosen, "begun while it was still on the display"
    assert seats.chosen("box") == "" and Cursors(file).chosen("box") == ""


def test_an_unreadable_file_is_no_choice(tmp_path):
    for text in ("", "[]", '{"box": 1}'):
        (tmp_path / "c.json").write_text(text)
        assert Cursors(tmp_path / "c.json").chosen("box") == ""


def test_the_box_chooses(api, w):
    w.heard = "Hallo."
    mac, windows = Computer(w.server.cursors), Computer(w.server.cursors, "windows", idle=60)
    both = {"names": ["Mac", "Windows"], "there": True}
    assert api.get("/api/box/cursor", params={"device": "box1"}).json() == both | {"name": "Mac", "chosen": False}
    assert api.post("/api/box/cursor", params={"device": "box1", "to": "Windows"}).json() == both | {"name": "Windows", "chosen": True}
    assert dictated(api, insert="1")["inserted"] == "windows" and not mac.got
    windows.join()
    time.sleep(cursors.BETWEEN_S + 0.05)
    assert api.get("/api/box/cursor", params={"device": "box1"}).json() == {"name": "Windows", "names": ["Mac"], "chosen": True, "there": False}
    assert api.post(f"/api/dictations/{KEY}/insert", params={"device": "box1"}).json() == {"inserted": ""} and not mac.got


@pytest.mark.parametrize("lang,said,to,text", [
    (de, "Diktiere auf Windows: Hallo Anna.", "windows", "Hallo Anna."),
    (de, "Kiste, diktiere an den Mac hallo Anna.", "mac", "Hallo Anna."),
    (de, "Diktiere. Auf Windows. Hallo Anna.", "windows", "Hallo Anna."),
    (de, "Diktiere auf dem Windows-Rechner, hallo Anna.", "windows", "Hallo Anna."),
    (de, "Diktiere: Auf Windows läuft das.", "", "Auf Windows läuft das."),
    (de, "Diktiere hallo Anna, auf Windows läuft das.", "", "Hallo Anna, auf Windows läuft das."),
    (de, "Diktiere an Macarena.", "", "An Macarena."),
    (en, "Dictate to my MacBook: dear Anna.", "mac", "Dear Anna."),
    (en, "Dictate: On Windows this works.", "", "On Windows this works.")])
def test_the_computer_is_said(w, monkeypatch, lang, said, to, text):
    w.server.dictation.quick, w.heard = None, said
    monkeypatch.setattr(w.server.pipeline, "lang", lang)
    both = [Computer(w.server.cursors, "mac", idle=5), Computer(w.server.cursors, "windows", idle=60)]
    w.server.cursors.choose("box1", "linux")
    job = w.ask(source="box", can=4, device="box1")
    assert w.server.texts.get(job["id"]) == text
    assert {c.device: c.got for c in both} == {c.device: [text] if c.device == to else [] for c in both}
    assert job["answer"] == (lang.DICTATE_INSERTED if to else lang.DICTATE_ABSENT.format(name="Linux"))
    assert w.server.cursors.chosen("box1") == "linux", "what is said counts for this text only"


def test_said_to_an_app_for_another_computer(w):
    """The app on the Mac writes its own texts itself, the others go to where they belong."""
    w.server.dictation.quick, w.heard = None, "Diktiere auf Windows: hallo Anna."
    windows = Computer(w.server.cursors, "windows")
    job = w.ask(source="desktop", inserts="1", device="mac")
    assert job["answer"] == de.DICTATE_INSERTED and "dictated" not in job and windows.got == ["Hallo Anna."]
    assert w.ask(source="desktop", inserts="1", device="windows")["dictated"]
    windows.join()
    time.sleep(cursors.BETWEEN_S + 0.05)
    assert w.ask(source="desktop", inserts="1", device="mac")["answer"] == de.DICTATE_ABSENT.format(name="Windows")


def test_chosen_in_an_app(api, w):
    """The app on the Mac names the computer each time. The one used last, or a choice on a box, does not count for it."""
    w.heard = "Hallo Anna."
    office, windows = Computer(w.server.cursors, "büro", idle=1), Computer(w.server.cursors, "windows", idle=4000)
    assert dictated(api, insert="1", device="mac", to="Windows")["inserted"] == "windows" and windows.got == ["Hallo Anna."]
    assert api.post(f"/api/dictations/{KEY}/insert", params={"device": "mac", "to": "Büro"}).json() == {"inserted": "büro"} and office.got == ["Hallo Anna."]
    time.sleep(cursors.BETWEEN_S + 0.05)
    office = Computer(w.server.cursors, "büro")
    assert api.post(f"/api/dictations/{KEY}/insert", params={"device": "mac", "to": "Windows"}).json() == {"inserted": ""} and not office.got


@pytest.mark.parametrize("said,to", [("Diktiere hallo Anna.", "windows"), ("Diktiere auf dem Mac: hallo Anna.", ""), ("Diktiere im Büro: hallo Anna.", "büro")])
def test_chosen_in_an_app_and_said_like_a_question(w, said, to):
    w.server.dictation.quick, w.heard = None, said
    both = [Computer(w.server.cursors, "büro"), Computer(w.server.cursors, "windows")]
    job = w.ask(source="desktop", inserts="1", device="mac", to="windows")
    assert {c.device: c.got for c in both} == {c.device: ["Hallo Anna."] if c.device == to else [] for c in both}
    assert bool(job.get("dictated")) == (not to), "what is said comes first"


def test_a_computer_and_no_text(w):
    w.heard = "Diktiere auf Windows."
    assert w.ask(source="box", can=4)["answer"] == de.DICTATE_EMPTY


def test_an_older_box_asks_as_always(w):
    w.heard = "Diktiere hallo Anna."
    assert w.ask(source="box", can=3)["answer"] not in (de.DICTATE_INSERTED, de.DICTATE_KEPT)


def test_not_what_was_recorded_long_ago(w):
    w.server.dictation.quick, w.heard = None, "Diktiere hallo Anna."
    mac = Computer(w.server.cursors)
    job = w.ask(source="box", can=4, recorded_at=int(time.time()) - 3600)
    assert not mac.got and w.server.texts.get(job["id"]) == "Hallo Anna."


@pytest.mark.parametrize("score, secs, owner", [(0.7, 3.0, True), (0.1, 3.0, False), (0.3, 0.7, False), (None, 0.0, False)])
def test_whose_voice_it_is(w, monkeypatch, tmp_path, score, secs, owner):
    import speaker
    monkeypatch.setattr(speaker, "score_file", lambda path: (score, secs))
    monkeypatch.setattr(w.server.voices, "mode", "on")
    assert w.server.voices.is_owner(tmp_path / "x.wav") is owner
    monkeypatch.setattr(w.server.voices, "mode", "off")
    assert w.server.voices.is_owner(tmp_path / "x.wav")


# ------------------------------------------------------------------ about what stands there

class Knows(threading.Thread):
    """An app that can say what is marked, and is asked for it before it gets the text."""

    def __init__(self, api, **place):
        super().__init__(daemon=True)
        self.api, self.place, self.got = api, place, []
        self.start()

    def run(self):
        for _ in range(2):
            seat = self.api.get("/api/cursor", params={"device": "mac", "idle": 1, "wait": 3, "looks": 1}).json()
            if seat.get("look"):
                self.api.post(f"/api/cursor/{seat['id']}/place", json=self.place)
            elif seat["id"]:
                self.got.append(self.api.post(f"/api/cursor/{seat['id']}").json())
                self.api.post(f"/api/cursor/{seat['id']}/done", params={"ok": "1"})


def says(w, answer):
    def quick(instructions, text):
        w.asked = text()[0]
        yield Say(answer)
    w.server.dictation.quick = quick


def ready(w):
    while not w.server.cursors.ready():
        time.sleep(0.005)


@pytest.mark.parametrize("place,answer,got,shown", [
    ({"marked": "das Screen"}, "der Screen", {"text": "der Screen", "enter": False, "change": "change"}, "der Screen"),
    ({"before": "Bis Dienstag."}, "DELETE", {"text": "", "enter": False, "change": "delete"}, de.DICTATE_DELETED),
    ({}, "Hallo Anna.", {"text": "Hallo Anna.", "enter": False}, "Hallo Anna.")])
def test_only_the_button_of_the_box(api, w, place, answer, got, shown):
    says(w, answer)
    w.heard, mac = "Hallo Anna", Knows(api, **place)
    ready(w)
    out = dictated(api, insert="1")
    mac.join(5)
    assert (mac.got, out["inserted"], out["text"]) == ([got], "mac", shown)


def test_what_is_marked_is_not_shown_to_another_voice(api, w, monkeypatch):
    monkeypatch.setattr(w.server.voices, "is_owner", lambda recording: False)
    says(w, "Hallo Anna.")
    w.heard, mac = "Hallo Anna", Knows(api, marked="Geheim")
    ready(w)
    assert dictated(api, insert="1")["inserted"] == "" and "Geheim" not in w.asked and not mac.got


def test_a_change_that_did_not_work(api, w):
    says(w, "")
    w.heard, mac = "Kürzer", Knows(api, marked="Ein langer Text.")
    ready(w)
    out = dictated(api, insert="1")
    assert (out["change"], out["inserted"], out["text"]) == ("failed", "", de.DICTATE_UNCHANGED) and not mac.got


def test_a_change_said_like_a_question(w):
    api = TestClient(create_app(w.server), headers={"Authorization": "Bearer t"})
    says(w, "der Screen")
    w.heard, mac = "Diktiere falscher Artikel", Knows(api, marked="das Screen")
    ready(w)
    job = w.ask(source="box", can=4, device="box1")
    mac.join(5)
    assert job["answer"] == de.DICTATE_CHANGED and [g["text"] for g in mac.got] == ["der Screen"], "and small, as it stood there"


def test_an_older_app_is_not_asked(api, w):
    says(w, "Hallo Anna.")
    w.heard, mac = "Hallo Anna", Computer(w.server.cursors)
    assert dictated(api, insert="1")["inserted"] == "mac" and mac.got == ["Hallo Anna."]


def test_an_app_that_does_not_say_it_in_time():
    seats = Cursors()
    threading.Thread(target=lambda: seats.wait("mac", 1, 2, True), daemon=True).start()
    while not seats.ready():
        time.sleep(0.005)
    began = time.monotonic()
    assert seats.look("box") is None and time.monotonic() - began < 1 and not seats.looked("gone", {})
