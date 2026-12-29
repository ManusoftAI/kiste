"""Dictated to the box, written on the computer: only for the owner, only now, only once."""
import threading
import time

import pytest
from fastapi.testclient import TestClient

from kiste import cursors
from kiste.api import create_app
from kiste.cursors import Cursors
from kiste.lang import de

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
        key = self.seats.wait(self.device, self.idle, 3)
        if key and self.takes:
            offer = self.seats.take(key)
            self.got.append(offer.text)
            self.enter.append(offer.enter)
            self.seats.written(key, self.writes)


@pytest.fixture(autouse=True)
def fast(monkeypatch):
    for name in ("TAKEN_S", "WRITTEN_S", "BETWEEN_S"):
        monkeypatch.setattr(cursors, name, 0.2)


def test_written_where_the_owner_sits():
    seats = Cursors()
    old, new = Computer(seats, "old", idle=500), Computer(seats, "new", idle=3)
    assert seats.insert(KEY, "Hallo Anna.", "box") == "new" and new.got == ["Hallo Anna."] and not old.got
    assert seats.insert(KEY, "Hallo Anna.", "box") == "new" and not old.got, "sent again, because the box did not get the answer"


@pytest.mark.parametrize("how", [{"takes": False}, {"writes": False}, {"idle": cursors.IDLE_MAX_S}, {"device": "box"}])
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
    assert not seats.ready("box") and seats.wait("mac", 0, 0) == ""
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
    assert api.get("/api/box/cursor", params={"device": "box1"}).json() == {"name": "Mac"}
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
