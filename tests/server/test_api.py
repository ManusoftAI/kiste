"""The HTTP interface as the box and the phone use it."""
import hashlib
import json
import shutil
import threading
import time
import uuid
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timedelta, timezone

import pytest
from fastapi.testclient import TestClient
from starlette.requests import ClientDisconnect

from kiste import api as api_module
from kiste.api import create_app

H = {"Authorization": "Bearer t"}


@pytest.fixture
def api(w):
    """TestClient without start-up (no models, no ping), but with a worker thread."""
    threading.Thread(target=w.pipeline.work, daemon=True).start()
    c = TestClient(create_app(w.server), headers=H)
    c.w = w
    return c


def test_says_its_version(api):
    assert api.get("/api/version").json()["version"][0].isdigit()


def upload(api, **data):
    return api.post("/api/ask", params={"wait": 5}, data=data, files={"audio": ("a.wav", b"RIFF", "audio/wav")})


def test_every_route_needs_the_token(api):
    paths = [(m, r.path) for r in api.app.routes if r.path.startswith("/api") for m in r.methods]
    assert len(paths) > 10
    for m, p in paths:
        url = p.replace("{job_id}", str(uuid.uuid4())).replace("{n}", "1")
        for headers in ({"Authorization": ""}, {"Authorization": "Bearer falsch"}):
            assert api.request(m, url, headers=headers).status_code == 401, (m, p)
    assert api.get("/health", headers={"Authorization": ""}).json()["ok"]


def test_ask_and_read_parts(api):
    api.w.answer = ["Eins.", "Zwei."]
    j = upload(api, source="box").json()
    assert (j["status"], j["who"], j["parts"]) == ("done", "owner", 2)
    n1 = api.get(f"/api/jobs/{j['id']}/next?after=0").json()
    n2 = api.get(f"/api/jobs/{j['id']}/next?after=1").json()
    assert (n1["ready"], n1["part"], n1["more"], n1["text"]) == ("yes", 1, "yes", "Eins.")
    assert (n2["part"], n2["more"], n2["text"]) == (2, "no", "Zwei.")
    assert len(api.get(n2["url"]).content) > 200
    assert api.get(f"/api/jobs/{j['id']}/next?after=2&wait=0").json()["ready"] == "no"
    assert api.get(f"/api/jobs/{j['id']}/parts/3").status_code == 404


def test_error_comes_as_one_part(api):
    api.w.heard = ""
    j = upload(api).json()
    n = api.get(f"/api/jobs/{j['id']}/next?after=0").json()
    assert (n["status"], n["ready"], n["more"], n["text"], n["empty"]) == ("error", "yes", "no", "Ich habe nichts verstanden.", "yes")


def test_same_id_is_one_question(api):
    i = str(uuid.uuid4())
    assert upload(api, id=i).json()["id"] == upload(api, id=i).json()["id"] == i
    assert len(api.w.calls) == 1


def test_reply_knows_the_voice_immediately(api):
    """The box must know at once who is speaking, or it reads the owner's answers to the child."""
    release = api.w.gate = threading.Event()
    api.w.voice = (0.1, 3.0)
    j = api.post("/api/ask?wait=0", files={"audio": ("a.wav", b"x", "audio/wav")}).json()
    release.set()
    assert j["who"] == "kids" and j["done"] is False


def test_long_poll_returns_as_soon_as_a_part_is_ready(api):
    i = api.w.new_job(status="thinking", parts=[])
    threading.Timer(0.3, lambda: api.w.jobs.update(i, parts=["part1.m4a"], part_texts=["Da."])).start()
    t = time.monotonic()
    n = api.get(f"/api/jobs/{i}/next?after=0&wait=10").json()
    assert n["ready"] == "yes" and n["more"] == "yes" and time.monotonic() - t < 2


@pytest.mark.parametrize("fields,ok", [({"recorded_at": int(time.time()) - 900}, True), ({"recorded_at": 5}, False),
                                       ({"recorded_at": int(time.time()) + 9000}, False)])
def test_recorded_at_only_if_plausible(api, fields, ok, monkeypatch):
    monkeypatch.setattr("kiste.pipeline.GATHER_S", 0.1)
    upload(api, **fields)
    assert ("offline" in api.w.calls[0][1]) == ok


def test_box_says_which_servers_it_knows(api):
    there = '[{"id":1,"name":"Home","place":"home","on":true},{"id":2,"name":"Mac","place":""}]'
    job = api.w.jobs.load(upload(api, source="box", can="3", servers=there).json()["id"])
    assert [(s["id"], s["name"], s["on"]) for s in job["servers"]] == [(1, "Home", True), (2, "Mac", False)]
    assert "servers" not in api.w.jobs.load(upload(api, source="box", can="3", servers="nonsense").json()["id"])


def test_bad_requests(api):
    assert api.post("/api/ask").status_code == 400
    assert upload(api, id="../../etc").status_code == 400
    assert api.get("/api/jobs/..%2F..%2Fetc").status_code == 404
    assert api.get(f"/api/jobs/{uuid.uuid4()}").status_code == 404
    for r in (api.get("/api/jobs?limit=many"), upload(api, heard="x"), *(api.post("/api/say", content=body, headers={
            "content-type": "application/json"}) for body in ("{", "[1]", "7", '"text"'))):
        assert r.status_code == 400 and list(r.json()) == ["error"], r.text


def test_waiting_calls_do_not_keep_others_out(api):
    """All calls shared 40 threads, and one that waits holds its thread for up to 55 s."""
    i = api.w.new_job(transcript="x")
    with ThreadPoolExecutor(60) as pool:
        waiting = [pool.submit(api.get, f"/api/jobs/{i}/next?wait=20") for _ in range(60)]
        time.sleep(0.5)
        start = time.monotonic()
        assert api.get("/api/jobs").status_code == 200 and time.monotonic() - start < 3
        api.w.pipeline.process(i)
        assert all(w.result().status_code == 200 for w in waiting)


def test_the_same_upload_twice_at_once(api, monkeypatch):
    """The second one must not set the first one back to the beginning."""
    i, real = str(uuid.uuid4()), api.w.jobs.load
    first = upload(api, id=i).json()
    missed = iter([None])   # the look before the upload came too early
    monkeypatch.setattr(api.w.jobs, "load", lambda job_id: next(missed, None) if job_id == i and not seen.append(1) and len(seen) == 1
                        else real(job_id))
    seen = []
    second = upload(api, id=i).json()
    assert first["status"] == second["status"] == "done" and len(api.w.calls) == 1


def test_broken_off_upload_leaves_nothing(api):
    def half():
        yield b"RIFF"
        raise ConnectionError
    with pytest.raises(ConnectionError):
        api.post("/api/say", content=half(), headers={"content-type": "audio/wav"})
    assert not api.w.jobs.folder.exists() or not list(api.w.jobs.folder.iterdir())


def test_too_large_leaves_nothing(api, monkeypatch):
    monkeypatch.setattr(api_module, "MAX_UPLOAD", 3)
    assert upload(api).status_code == 413 and not list(api.w.jobs.folder.iterdir())


def test_say_json(api):
    r = api.post("/api/say?wait=5", json={"text": "Hallo"})
    assert r.status_code == 200 and api.w.calls == [("owner", "Hallo")]


def test_list_jobs_since(api):
    a = upload(api).json()
    time.sleep(0.01)
    assert [j["id"] for j in api.get("/api/jobs").json()] == [a["id"]]
    assert api.get("/api/jobs", params={"since": "2099-01-01"}).json() == []


def test_two_boxes_at_one_server(api):
    """Each asks every minute for answers it has not read out yet. Without telling them apart, the kitchen read out what
    was asked in the living room."""
    kitchen, living, old = (upload(api, source="box", **d).json()["id"] for d in ({"device": "a1b2c3"}, {"device": "d4e5f6"}, {}))
    for minute, job_id in enumerate((kitchen, living, old)):   # in the same second any order would do
        api.w.jobs.update(job_id, created=f"2026-12-23T12:0{minute}:00+00:00")

    def listed(**params):
        return {j["id"] for j in api.get("/api/jobs", params=params).json()}
    assert listed(device="a1b2c3") == {kitchen, old} and listed(device="d4e5f6") == {living, old}, "old: before it had a name"
    assert listed() == {kitchen, living, old}
    assert listed(device="d4e5f6", limit=1) == {old} and listed(device="a1b2c3", limit=2) == {kitchen, old}
    api.w.jobs._index = None   # read again from disk, as after a restart
    assert listed(device="a1b2c3") == {kitchen, old}
    assert "device" not in api.w.jobs.load(upload(api, device="/../ ").json()["id"])
    for device in ("a1b2c3", "d4e5f6"):   # both have been started seven times
        assert "dup" not in api.post(f"/api/box/log?boot=00000007&pos=0&device={device}", content=b"line\n").json()


def test_the_box_can_read_all_of_health(api):
    """Older boxes take at most 127 bytes, and with more they believe that the server is gone."""
    assert len(api.get("/health").content) < 128


def test_since_in_every_way_to_write_a_time(api):
    """Times are compared as text. 19:00+01:00 is before 18:30+00:00, and a + in an address arrives as a space."""
    job = upload(api).json()
    changed = datetime.fromisoformat(job["updated"])
    for seconds, found in ((-1, [job["id"]]), (1, [])):
        utc = changed + timedelta(seconds=seconds)
        berlin, west = (utc.astimezone(timezone(timedelta(hours=h))).isoformat() for h in (1, -5))
        for since in (utc.isoformat(), berlin, west, utc.isoformat().replace("+00:00", "Z"), utc.replace(tzinfo=None).isoformat(),
                      utc.strftime("%Y-%m-%d %H:%M:%S")):
            assert [j["id"] for j in api.get("/api/jobs", params={"since": since}).json()] == found, since
            assert [j["id"] for j in api.get(f"/api/jobs?since={since}").json()] == found, f"{since} not encoded"
    assert api.get("/api/jobs?since=yesterday").status_code == 200


def test_unfinished_jobs_survive_restart(w):
    i = w.new_job(status="thinking", transcript="x")
    w.pipeline.start()
    assert w.jobs.wait(i, 10)["status"] == "done"


def test_a_question_that_kills_the_server_is_not_asked_forever(w):
    """The service starts again after a crash, and so did the question that caused it."""
    bad, good = w.new_job(status="transcribing", transcript="x", tries=3), w.new_job(status="thinking", transcript="y", tries=2)
    w.pipeline.start()
    assert w.jobs.wait(good, 10)["status"] == "done" and w.jobs.load(bad)["error"] == w.lang.FAILED
    assert w.calls == [("owner", "y")] and w.jobs.load(good)["tries"] == 3


def test_box_firmware(api, monkeypatch):
    monkeypatch.setattr("kiste.box.timezone_rule", lambda: "EST5EDT,M3.2.0,M11.1.0")
    nothing = api.get("/api/box/firmware?version=0&ip=1.2.3.4")
    assert nothing.status_code == 200 and nothing.json() == {"error": "no firmware built", "tz": "EST5EDT,M3.2.0,M11.1.0"}
    assert json.loads(api.w.box.state_file.read_text())["ip"] == "1.2.3.4"   # `kiste box` waits for this
    api.w.box.dist.mkdir(parents=True)
    (api.w.box.dist / "firmware.bin").write_bytes(b"fw")
    m = {"version": "1", "size": 2, "sha256": hashlib.sha256(b"fw").hexdigest()}
    (api.w.box.dist / "manifest.json").write_text(json.dumps(m))
    assert api.get("/api/box/firmware?version=0&ip=1.2.3.4&reset=panic").json() == {**m, "tz": "EST5EDT,M3.2.0,M11.1.0"}
    assert api.get("/api/box/firmware.bin").content == b"fw"
    assert json.loads(api.w.box.state_file.read_text())["reset"] == "panic"
    assert api.get("/api/box/firmware?version=0&config=1").json()["config"] == {}   # all defaults, also those that were set before
    api.w.box.settings = {"sleep_after": 30}
    assert api.get("/api/box/firmware?version=0&config=1").json() == {**m, "tz": "EST5EDT,M3.2.0,M11.1.0", "config": {"sleep_after": 30}}
    assert "config" not in api.get("/api/box/firmware?version=0").json()   # older boxes have no room for it


def test_box_status_and_log(api):
    api.w.box.ap_names["020000000001"] = "eg"
    api.post("/api/box/status?bat=80&screen=on,x%0Ay&bssid=02:00:00:00:00:01")
    row = api.w.box.battery_log.read_text().splitlines()
    assert len(row) == 2 and row[1].count(",") == row[0].count(",") and row[1].endswith(",eg")
    boot = uuid.uuid4().hex[:8]
    for _ in range(2):   # the answer got lost: the same piece once more
        api.post(f"/api/box/log?boot={boot}&pos=0", content=b"Zeile 1\n")
    assert next(api.w.box.log_dir.glob("*.log")).read_text().count("Zeile 1") == 1
    api.post(f"/api/box/log?boot={boot}&pos=100", content=b"E (1) adapter: Failed to acquire LVGL lock\n" * 3 + b"Zeile 2\n")
    text = next(api.w.box.log_dir.glob("*.log")).read_text()
    assert "Zeile 2\n(display busy: 3 times)\n" in text and "LVGL" not in text
    assert api.post("/api/box/log", content=b"x" * 70000).status_code == 413


def test_list_reads_only_what_it_returns(w, monkeypatch):
    ids = [w.new_job(created=f"2026-01-01T00:00:{n:02}+00:00", updated=f"2026-01-01T00:00:{n:02}+00:00") for n in range(9)]
    assert [j["id"] for j in w.jobs.recent("", 3)] == ids[-3:], "newest last"
    read, load = [], w.jobs.load
    monkeypatch.setattr(w.jobs, "load", lambda i: read.append(i) or load(i))
    assert [j["id"] for j in w.jobs.recent("", 3)] == ids[-3:] and len(read) == 3
    w.jobs.update(ids[0], status="done")   # an old one that has changed
    new = w.new_job()
    assert [j["id"] for j in w.jobs.recent("2026-01-02", 9)] == [ids[0], new]
    shutil.rmtree(w.jobs.dir(ids[-1]))     # cleaned up, e.g. by the kids mode
    assert [j["id"] for j in w.jobs.recent("", 3)] == [*ids[-3:-1], new]


def test_a_lost_connection_is_no_error_in_the_log(api, monkeypatch):
    async def body(_self):
        raise ClientDisconnect()
    monkeypatch.setattr("starlette.requests.Request.body", body)
    assert api.post("/api/box/log", content=b"x").status_code == 499
