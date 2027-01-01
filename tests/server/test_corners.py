"""What rarely happens: files that cannot be read, disks that are full, programs that end too early. The answer has to come all the same,
and in doubt nobody gets in."""
import hashlib
import io
import json
import os
import runpy
import subprocess
import sys
import tarfile
import threading
import time
import types
import uuid
from pathlib import Path

import numpy as np
import pytest

import speaker
from conftest import ROOT, World, beep
from kiste import agent_process, audio, box as box_module, cursors, dictation, do, lexicon, server as server_module
from kiste.adapters.brain import _claude, claude_code, openai_compatible
from kiste.adapters.stt import parakeet, whisper
from kiste.adapters.tts import piper
from kiste.api import create_app
from kiste.apps.meetings import samples, speakers
from kiste.arrivals import Arrivals
from kiste.contracts import BrainError, Capabilities, Done, FollowUps, Say, Turn, Working
from kiste.conversation import Interruptions
from kiste.lang import de, en
from kiste.profiles import Diary
from kiste.settings import Settings
from kiste.speech import Voice
from test_api import H, api, upload  # noqa: F401


def broken(*_, **__):
    raise OSError("disk full")


class Enough(Exception):
    """Ends a loop that has no end."""


def once(monkeypatch, module):
    """The loop in this module ends at its first pause."""
    def sleep(_):
        raise Enough
    monkeypatch.setattr(module, "time", types.SimpleNamespace(sleep=sleep, time=time.time, monotonic=time.monotonic, strftime=time.strftime))


# ------------------------------------------------------------------ api.py

def test_what_nobody_should_send(api, monkeypatch):  # noqa: F811
    nobody = str(uuid.uuid4())
    for method, path, code in (("get", "/api/jobs/nonsense", 404), ("get", f"/api/jobs/{nobody}", 404), ("get", f"/api/jobs/{nobody}/next?wait=0", 404),
                               ("get", f"/api/jobs/{nobody}/audio", 404), ("get", "/api/box/firmware.bin", 404), ("post", f"/api/cursor/{nobody}", 410)):
        assert getattr(api, method)(path).status_code == code, path
    place = f"/api/cursor/{nobody}/place"
    assert [api.post(place, content=c).status_code for c in (b"{}", b"[]", b"no json", b"x" * (1 << 20) + b"xx")] == [410, 400, 400, 413]
    for body, code in (({"text": " "}, 400), (["a"], 400)):
        assert api.post("/api/say?wait=0", json=body).status_code == code
    assert api.post("/api/ask", data={"about": "no app"}, files={"audio": ("a.wav", b"x")}).status_code == 400
    assert api.post("/api/ask").status_code == 400


def test_the_same_text_twice_is_one_question(api):  # noqa: F811
    i = str(uuid.uuid4())
    first, second = (api.post(f"/api/say?wait=5&id={i}", json={"text": "Hallo"}).json() for _ in range(2))
    assert first["id"] == second["id"] == i and len(api.w.calls) == 1


def test_what_the_app_says_about_itself(api):  # noqa: F811
    j = upload(api, source="app", can="3", does="meeting.start open.home nonsense server", inserts="1", to="Win dows!", interrupted=str(uuid.uuid4()), heard="2").json()
    job = api.w.jobs.load(j["id"])
    assert job["does"] == ["meeting.start", "open.home", "server"] and (job["inserts"], job["to"]) == ("1", "windows") and job["cut"]["heard"] == 2


def test_an_odd_file_name(api):  # noqa: F811
    j = api.post("/api/ask?wait=5", files={"audio": ("a.b/../../etc", b"RIFF")}).json()
    assert api.w.jobs.load(j["id"])["input"] == "input.m4a"


def test_the_whole_answer_in_every_format(api):  # noqa: F811
    j = upload(api).json()
    types_ = [api.get(f"/api/jobs/{j['id']}/{what}").headers["content-type"] for what in ("audio", "audio?format=wav", "parts/1", "parts/1?format=mp3")]
    assert types_ == ["audio/mp4", "audio/mp4", "audio/mp4", "audio/mpeg"]   # the whole answer is put together, there is no WAV of it
    fixed = api.w.new_job(status="done", audio="answer.wav")
    (api.w.jobs.dir(fixed) / "answer.wav").write_bytes(beep())
    assert [api.get(f"/api/jobs/{fixed}/audio{q}").headers["content-type"] for q in ("", "?format=wav")] == ["audio/wav", "audio/wav"]


def test_new_conversation_and_quota(api, monkeypatch):  # noqa: F811
    done = []
    monkeypatch.setattr(api.w.owner.memory, "reset", lambda: done.append(1))
    assert api.post("/api/conversation/new").json() == {"ok": True} and done == [1]
    assert api.get("/api/box/usage").json()["error"] == api.w.lang.NO_QUOTA


def test_the_server_starts_with_the_app(w, monkeypatch):
    from fastapi.testclient import TestClient
    started = []
    monkeypatch.setattr(w.server, "start", lambda: started.append(1))
    with TestClient(create_app(w.server), headers=H) as c:
        assert started == [1] and c.get("/health").json()["ok"]


# ------------------------------------------------------------------ brains

PLAY = """import json, sys
for line in sys.stdin: pass
for e in json.loads(open(sys.argv[1]).read()): print(json.dumps(e), flush=True)
"""


def claude(tmp_path, *events, **more):
    (tmp_path / "play.py").write_text(PLAY)
    (tmp_path / "events").write_text(json.dumps(events))
    usage = types.SimpleNamespace(seen=[], record=lambda ev: usage.seen.append(ev))
    out = list(_claude.run([sys.executable, str(tmp_path / "play.py"), str(tmp_path / "events")], str(tmp_path), 20, usage, **more))
    return out, usage.seen


def test_claude_works_and_reports_its_limits(tmp_path):
    out, seen = claude(tmp_path, {"type": "rate_limit_event", "x": 1}, {"type": "assistant", "message": {"content": [{"type": "tool_use", "name": "Bash"}, {"type": "text", "text": "Fertig."}]}},
                       {"type": "result", "result": "Fertig.", "session_id": "s"}, text="los")
    assert out == [Working("Bash"), Say("Fertig."), Done("s")] and seen == [{"type": "rate_limit_event", "x": 1}]


def test_claude_ends_before_it_hears_the_question(tmp_path):
    def later():
        time.sleep(0.5)
        return "x" * 200_000, 5.0
    with pytest.raises(BrainError, match="kaputt"):
        list(_claude.run([sys.executable, "-c", "import sys; sys.exit('kaputt')"], str(tmp_path), 20, None, text=later))


def test_the_command_for_claude(tmp_path, monkeypatch):
    s = Settings({"KISTE_CLAUDE_CODE_PROGRAM": "claude", "KISTE_CLAUDE_CODE_MODEL": "small", "KISTE_CLAUDE_CODE_FOLDER": str(tmp_path), "VOICE_DATA": str(tmp_path)}, tmp_path)
    brain = claude_code.create(s)
    cmd = brain.command(Turn("- milk", title="Voice Mon"), "id")
    assert cmd[cmd.index("--name") + 1] == "Voice Mon" and cmd[cmd.index("--model") + 1] == "small" and cmd[-2:] == ["--", "- milk"]
    ran = []
    monkeypatch.setattr(_claude, "run", lambda cmd, folder, *a, **k: ran.append((cmd, folder, k["text"])) or iter(()))
    brain.read(Turn("a text", "be brief"))
    assert ran[0][0][ran[0][0].index("--tools") + 1] == "" and ran[0][1] != str(tmp_path) and ran[0][2] == "a text", "without tools and not in the folder of the owner"
    monkeypatch.setattr(brain._usage, "snapshot", lambda refresh: {"fresh": refresh})
    assert brain.usage(True) == {"fresh": True}


def test_who_has_it_open_cannot_always_be_found_out(monkeypatch):
    real = Path.read_bytes
    monkeypatch.setattr(Path, "read_bytes", lambda self: broken() if self.name == "cmdline" else real(self))
    assert list(claude_code._command_lines()) == []
    monkeypatch.setattr(claude_code, "Path", lambda _: types.SimpleNamespace(exists=lambda: False))
    monkeypatch.setattr(claude_code.subprocess, "run", broken)
    assert list(claude_code._command_lines()) == []


def test_an_agent_that_does_not_exist(tmp_path):
    with pytest.raises(OSError):
        with agent_process.AgentProcess(["/no/such/agent"], str(tmp_path), 5):
            pass


def test_an_agent_that_does_not_listen(tmp_path):
    """It ends at once: nothing breaks, and its output says why."""
    with agent_process.AgentProcess([sys.executable, "-c", "print('[1]'); print('noise'); print('{\"a\": 1}')"], str(tmp_path), 20, text="x" * 500_000, keep_open=True) as agent:
        assert list(agent) == [{"a": 1}]
    assert agent.code == 0
    agent.kill()   # it is gone already


def test_input_from_a_file(tmp_path):
    with agent_process.AgentProcess([sys.executable, "-c", "import json, sys; print(json.dumps({'n': len(sys.stdin.read())}))"], str(tmp_path), 20, text="ü" * 300_000) as agent:
        assert list(agent) == [{"n": 300_000}]


def test_a_follow_up_nobody_takes():
    f = FollowUps()

    def closed(_):
        raise ValueError("write to closed file")
    f.open(closed)
    assert f.offer("und noch etwas") is False


def test_a_model_that_never_stops(monkeypatch):
    """A slow drip keeps the connection open for ever: the time counts for the whole answer."""
    import http.server

    class Slow(http.server.BaseHTTPRequestHandler):
        def do_POST(self):
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.end_headers()
            try:
                while True:
                    self.wfile.write(b'data: {"choices": [{"delta": {"content": "a"}}]}\n\n')
                    time.sleep(0.05)
            except OSError:
                pass

        def log_message(self, *_):
            pass
    there = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Slow)
    threading.Thread(target=there.serve_forever, daemon=True).start()
    brain = openai_compatible.create(Settings({"KISTE_OPENAI_COMPATIBLE_URL": f"http://127.0.0.1:{there.server_port}/v1", "KISTE_OPENAI_COMPATIBLE_MODEL": "m",
                                               "KISTE_OPENAI_COMPATIBLE_TIMEOUT": "1"}, ROOT))
    with pytest.raises(BrainError) as e:
        list(brain.ask(Turn("x")))
    assert e.value.kind == "timeout"
    there.shutdown()


# ------------------------------------------------------------------ ears and voices load only once

def test_models_are_loaded_once(monkeypatch, tmp_path):
    loaded = []

    class Model:
        def __init__(self, *a, **k):
            loaded.append(a[0] if a else k)

        def synthesize_wav(self, text, out):
            out.setnchannels(1), out.setsampwidth(2), out.setframerate(8000)
            out.writeframes(text.encode())
    monkeypatch.setitem(sys.modules, "faster_whisper", types.SimpleNamespace(WhisperModel=Model))
    ears = whisper.create(Settings({"KISTE_WHISPER_MODEL": "tiny"}, tmp_path))
    assert ears.load() is ears.load() and len(loaded) == 1
    monkeypatch.setitem(sys.modules, "onnx_asr", types.SimpleNamespace(load_model=lambda name, path: Model(name)))
    monkeypatch.setattr(parakeet, "download", lambda folder: loaded.append("download"))
    ears = parakeet.Parakeet(tmp_path)
    assert ears.load() is ears.load() and loaded[1:] == ["download", parakeet.MODEL]
    monkeypatch.setitem(sys.modules, "piper", types.SimpleNamespace(PiperVoice=types.SimpleNamespace(load=Model)))
    mouth = piper.create(Settings({}, tmp_path))
    assert mouth.speak("ab")[:4] == b"RIFF" and mouth.speak("cd")[-2:] == b"cd" and len(loaded) == 4


# ------------------------------------------------------------------ sound

def test_m4a_becomes_wav_again(tmp_path):
    import wave
    (tmp_path / "a.wav").write_bytes(beep(1.0))
    audio.wav_to_m4a([tmp_path / "a.wav"], tmp_path / "a.m4a")
    audio.m4a_to_wav(tmp_path / "a.m4a", tmp_path / "b.wav")
    with wave.open(str(tmp_path / "b.wav")) as w:
        assert (w.getnchannels(), w.getsampwidth()) == (1, 2) and w.getnframes() / w.getframerate() == pytest.approx(1.0, abs=0.15)


def test_a_voice_whose_helpers_break(caplog, monkeypatch, tmp_path):
    """Reading digits, or in the usual pitch, is better than silence."""
    def no(*_):
        raise RuntimeError("no")
    said = []
    voice = Voice(types.SimpleNamespace(speak=lambda t: said.append(t) or beep()), types.SimpleNamespace(numbers_to_words=no), types.SimpleNamespace(apply=no), pitch=0.9)
    monkeypatch.setattr(audio, "pitch_wav", no)
    voice.wav("3 Eier", tmp_path / "a.wav")
    assert said == ["3 Eier"] and (tmp_path / "a.wav").read_bytes() == beep() and len(caplog.records) == 3


def test_a_sound_that_cannot_be_played_leaves_the_rest(w, caplog):
    from kiste.speech import Reader

    def play(key, _wav):
        raise RuntimeError("broken") if key == "1" else LookupError("Von zwei gibt es nichts.")
    job = w.new_job()
    reader = Reader(w.jobs, w.pipeline.voice, job, play)
    reader.say("Hör zu: [[play 1]] und [[play 2]] Ende.")
    reader.finish()
    assert "Von zwei gibt es nichts." in w.spoken and any("playing" in r.message or "playing" in r.getMessage() for r in caplog.records)


# ------------------------------------------------------------------ numbers and words

@pytest.mark.parametrize("lang, text, want", [
    (de, "Bestellung 123456789", "Bestellung eins zwei drei vier fünf sechs sieben acht neun"), (de, "Am 5.6.24", "Am fünften Juni zweitausendvierundzwanzig"),
    (de, "Der 45. März", "Der fünfundvierzig. März"), (de, "1.234,5 Euro", "tausendzweihundertvierunddreißig Komma fünf Euro"),
    (en, "on 2026-13-45", "on two zero two six, one three, four five"), (en, "order 123456789", "order one two three four five six seven eight nine"),
    (en, "call 030 12", "call thirty twelve")])
def test_numbers_that_look_like_something_else(lang, text, want):
    """No 45th of March and no month 13, and an order number is read digit by digit."""
    assert lang.numbers_to_words(text) == want


def test_numbers_from_the_command_line():
    r = subprocess.run([sys.executable, "-m", "kiste.lang.de.numbers", "3", "Eier"], cwd=ROOT, capture_output=True, text=True, encoding="utf-8")
    assert r.stdout.strip() == "drei Eier"


def test_the_notes_in_english():
    assert "a: x" not in en.meanwhile_note("Alex", [("What?", "That.")]) and "Alex: What?\nYou: That." in en.meanwhile_note("Alex", [("What?", "That.")])
    assert "Alex says this while you are still working" in en.follow_up_note("Alex")


def test_the_meetings_in_english():
    """Every text exists in both languages and takes the same things."""
    from inspect import signature
    from kiste.apps.meetings.lang.de import Texts as german
    from kiste.apps.meetings.lang.en import Texts
    names = {n for n in vars(Texts) if not n.startswith("_")}
    assert names == {n for n in vars(german) if not n.startswith("_")}
    for n in names:
        if callable(getattr(Texts, n)):
            assert list(signature(getattr(Texts, n)).parameters) == list(signature(getattr(german, n)).parameters), n
    assert '"Budget"' in Texts.about("Alex", "Budget", "yesterday", "an hour", ["Alex", "Anna"]) and "nobody" in Texts.about("Alex", "Budget", "yesterday", "an hour", [])
    assert "failed several times" in Texts.empty("Alex", "Budget", "yesterday", True) and "Nobody spoke" in Texts.empty("Alex", "Budget", "yesterday", False)
    assert "do it delete KEY" in Texts.only_delete("do it", "KEY") and str(Path("/folder")) in Texts.with_files(Path("/folder"), "do it", "KEY")
    assert Texts.voice(2, "Anna", "3 min", 4, True) == "  2: Anna, name open, spoke 3 min, samples: 4"
    assert "[[play 2]]" in Texts.voices(["  2: Anna"], "Alex")
    assert "the rest is missing" in Texts.with_text("x" * 50, 10) and "missing" not in Texts.with_text("x" * 5, 10)


def test_a_dictionary_without_words(tmp_path):
    (tmp_path / "words.txt").write_text("# nothing\n")
    it = lexicon.Lexicon(tmp_path / "words.txt")
    assert it.apply("Hallo") == "Hallo"


# ------------------------------------------------------------------ files that cannot be written or read

def test_a_full_disk_costs_nothing_but_the_note(tmp_path, caplog, monkeypatch):
    monkeypatch.setattr(Path, "write_text", broken)
    Arrivals(None, None, None, tmp_path / "a.json").learn(2, 60)
    Interruptions(tmp_path / "cut.json").keep({"job": "x"})
    c = cursors.Cursors(tmp_path / "chosen.json")
    c.choose("box", "mac")
    assert c.chosen("box") == "mac" and len(caplog.records) == 3


def test_an_old_interruption_is_forgotten(tmp_path):
    it = Interruptions(tmp_path / "cut.json")
    (tmp_path / "cut.json").write_text(json.dumps({"job": "x", "at": time.time() - 9999}))
    assert it.take() is None and not (tmp_path / "cut.json").exists()


def test_dictations_and_diary_tidy_up(tmp_path, monkeypatch, caplog):
    texts = dictation.Texts(tmp_path / "texts")
    texts.add("a")
    (tmp_path / "texts/broken.json").write_text("{")
    once(monkeypatch, dictation)
    with pytest.raises(Enough):
        texts.purge_loop()
    assert [t["text"] for t in texts.all()] == ["a"]

    from kiste import profiles
    old = tmp_path / "jobs/old"
    for folder, content in (("old", {"who": "kids", "created": "2020-01-01T00:00:00+00:00"}), ("mine", {"who": "owner", "created": "2020-01-01T00:00:00+00:00"})):
        (tmp_path / "jobs" / folder).mkdir(parents=True)
        (tmp_path / "jobs" / folder / "job.json").write_text(json.dumps(content))
    (tmp_path / "jobs/bad").mkdir()
    (tmp_path / "jobs/bad/job.json").write_text("{")
    diary = Diary(tmp_path / "kids", 0, 30)
    assert not diary.limit_reached(), "0 = no limit"
    once(monkeypatch, profiles)
    with pytest.raises(Enough):
        diary.purge_loop(tmp_path / "jobs", ("kids",))
    assert not old.exists() and (tmp_path / "jobs/mine").exists() and (tmp_path / "jobs/bad").exists()
    monkeypatch.setattr(diary, "purge", broken)
    with pytest.raises(Enough):
        diary.purge_loop(tmp_path / "jobs", ("kids",))
    assert any("cleaning up" in r.getMessage() for r in caplog.records)


def test_summaries_go_on_after_a_failure(w, monkeypatch, caplog):
    it, rounds = w.server.summaries, []
    monkeypatch.setattr(it, "sum_up", lambda *_: "x")

    def wait(_):
        rounds.append(1)
        if len(rounds) > 1:
            raise Enough
    monkeypatch.setattr(it, "work", broken)
    monkeypatch.setattr(it, "_wake", types.SimpleNamespace(wait=wait, clear=lambda: None))
    with pytest.raises(Enough):
        it.loop()
    assert sum("summaries failed" in r.getMessage() for r in caplog.records) == 2


def test_the_log_of_the_box(tmp_path, monkeypatch):
    it = box_module.Box(tmp_path, tmp_path, {"aabbcc001122": "attic"})
    it.status("", 50, 3900, 1, "on", "idle", -50, 9, "1.0", 300, "AA:BB:CC:00:11:22", 6)
    it.status("10.0.0.7", 50, 3900, 1, "on", "idle", -50, 9, "1.0", -1, "", 6)
    assert json.loads((tmp_path / "box-charger.json").read_text())["icc_ma"] == 300 and it.battery_log.read_text().count("time,bat") == 1
    assert ",attic\n" in it.battery_log.read_text()
    it.log_dir.mkdir(parents=True, exist_ok=True)
    old = it.log_dir / "2020-01-01.log"
    old.write_text("x")
    os.utime(old, (0, 0))
    assert it.log(b"\n\n", "b", 0, 1, "1.0") and not old.exists()
    assert not it.log(b"\n\n", "b", 0, 1, "1.0"), "the same piece again"


# ------------------------------------------------------------------ cursors.py

def test_the_same_upload_twice_is_inserted_once(tmp_path):
    c = cursors.Cursors(tmp_path / "chosen.json")
    seat = []
    waits = threading.Thread(target=lambda: seat.append(c.wait("mac", 0, 5)))
    waits.start()
    while not c.names():
        time.sleep(0.01)
    key, got = str(uuid.uuid4()), []
    both = [threading.Thread(target=lambda: got.append(c.insert(key, "Hallo", "box"))) for _ in range(2)]
    both[0].start()
    waits.join()
    both[1].start()
    time.sleep(0.05)
    assert c.take(seat[0].key).text == "Hallo" and c.take(seat[0].key) is None, "only once"
    c.written(seat[0].key, True)
    for t in both:
        t.join()
    assert got == ["mac", "mac"]
    c.written("unknown", True)
    c._done.update({str(i): "" for i in range(300)})
    seat.clear()
    waits = threading.Thread(target=lambda: seat.append(c.wait("mac", 0, 5)))
    waits.start()
    while c._best("box") is None:
        time.sleep(0.01)
    t = threading.Thread(target=lambda: c.insert(str(uuid.uuid4()), "x", "box"))
    t.start()
    waits.join()
    c.take(seat[0].key)
    c.written(seat[0].key, False)
    t.join()
    assert len(c._done) == 200, "it does not grow for ever"


# ------------------------------------------------------------------ pipeline.py

def test_a_job_that_is_done_is_not_asked_again(w):
    i = w.ask()["id"]
    w.calls.clear()
    w.pipeline.process(i)
    w.pipeline.process(str(uuid.uuid4()))
    assert w.calls == []


def test_an_answer_without_words(w):
    """The owner hears that it is done; for a child it is an error, and the diary shows the question without an answer."""
    w.answer = []
    job = w.ask()
    assert job["status"] == "done" and job["audio"] and w.lang.FINISHED in w.spoken
    child = w.ask(voice=(0.1, 3.0))
    assert child["status"] == "error" and child["error"] == w.kids.failed


def test_an_answer_that_cannot_be_voiced(w, monkeypatch, caplog):
    monkeypatch.setattr(w.pipeline.voice, "wav", broken)
    job = w.ask()
    assert job["status"] == "error" and not job.get("audio"), "it says so instead of waiting for ever"


def test_the_worker_outlives_a_job_it_cannot_even_save(w, monkeypatch, caplog):
    real = w.jobs.update
    monkeypatch.setattr(w.pipeline, "process", broken)
    monkeypatch.setattr(w.jobs, "update", lambda i, **k: broken() if k.get("status") == "error" else real(i, **k))
    threading.Thread(target=w.pipeline.work, daemon=True).start()
    w.pipeline.queue.put(w.new_job(transcript="x"))
    w.pipeline.queue.join()
    assert any("could not save the error" in r.getMessage() for r in caplog.records)


def test_a_child_hears_only_that_it_was_not_understood(w):
    w.heard = ""
    job = w.ask(voice=(0.1, 3.0))
    assert job["who"] == "kids" and job["answer"] == w.kids.not_understood and "detail" not in job


def test_a_meeting_needs_a_checked_voice(w):
    w.heard = "Starte ein Meeting"
    assert w.ask(voice=(0.8, 3.0), can=9)["do"] == "meeting.start"
    short = w.ask(voice=(None, 0.4), can=9)   # right after the owner: probably the same person
    assert short["who"] == "short" and "do" not in short and short["answer"] == w.lang.TOO_SHORT


# ------------------------------------------------------------------ server.py

def test_typing_mistakes_in_the_settings_are_logged(world, tmp_path, caplog):
    (tmp_path / "config").mkdir()
    (tmp_path / "config/kiste.toml").write_text("nonsense = 1\n")
    world(KISTE_CONFIG=str(tmp_path / "config"))
    assert any("nobody knows these settings" in r.getMessage() for r in caplog.records)


def test_short_jobs_need_a_brain(w, monkeypatch):
    monkeypatch.setattr(w.owner, "could_run", lambda: False)
    for ask in (w.server._sum_up, w.server._think):
        with pytest.raises(BrainError, match="not set up"):
            ask("sum up", "text")


def test_short_jobs_use_the_brain_without_tools(tmp_path, monkeypatch):
    w = World(tmp_path, monkeypatch, brains={"owner": Capabilities(isolated=True)})
    w.answer = ["Kurz."]
    assert w.server._sum_up("sum up", "text") == w.server._think("sum up", "text") == "Kurz."


def test_a_brain_for_dictation_that_is_not_there(w, monkeypatch, caplog):
    monkeypatch.setattr(w.server.settings, "instead", lambda _: w.server.settings)
    monkeypatch.setitem(w.server.settings.env, "KISTE_DICTATION_BRAIN", "claude-code")
    monkeypatch.setattr(w.owner.brain, "is_ready", False)
    w.server._corrector()
    assert any("dictation.brain" in r.getMessage() for r in caplog.records)


def test_a_profile_that_cannot_be_read_is_nobody(w):
    w.profile.write_text("{")
    assert w.server._like_owner(np.array([1.0])) is None
    w.profile.write_text(json.dumps({"profiles": {"box": [1.0, 0.0]}}))
    assert w.server._like_owner(np.array([1.0, 0.0], np.float32)) == 1.0


def test_start_says_what_is_missing(world, monkeypatch, caplog):
    w = world(VOICE_TOKEN="")
    for loop in (w.box, w.server.texts, w.server.summaries, w.kids.diary):
        monkeypatch.setattr(loop, "ping_loop" if loop is w.box else "loop" if loop is w.server.summaries else "purge_loop", lambda *_: None)
    monkeypatch.setattr(server_module.restart, "watch", lambda _: None)
    monkeypatch.setattr(w.server, "load_models", lambda: None)
    monkeypatch.setattr(w.owner.brain, "is_ready", False)
    monkeypatch.setattr(w.pipeline, "start", lambda: None)
    w.server.start()
    said = " ".join(r.getMessage() for r in caplog.records)
    assert "token is not set" in said and "brain is not set up" in said


def test_the_voice_check_without_its_model(w, monkeypatch, caplog):
    monkeypatch.setattr(speaker, "extractor", broken)
    w.server.load_models()
    assert any("voice check does not load" in r.getMessage() for r in caplog.records) and w.server.voices.mode == "on", "it stays on: nobody gets in"
    monkeypatch.setattr(speaker, "extractor", lambda: None)
    w.profile.unlink()
    w.server.load_models()
    assert any("every recording is refused" in r.getMessage() for r in caplog.records)


def test_strangers_stay_out_when_the_check_breaks(w):
    for voice in (RuntimeError("no model"), (0.1, 3.0), (None, 0.2)):
        job = w.ask(voice=voice)
        assert job["who"] not in ("owner", "short") and not any(who == "owner" for who, _ in w.calls), voice


# ------------------------------------------------------------------ speaker.py

def test_the_model_for_voices(monkeypatch, tmp_path):
    made = []

    class Extractor:
        def __init__(self, cfg):
            made.append(cfg)

        def create_stream(self):
            return types.SimpleNamespace(accept_waveform=lambda rate, s: made.append((rate, len(s))), input_finished=lambda: None)

        def compute(self, _):
            return [3.0, 4.0]
    monkeypatch.setitem(sys.modules, "sherpa_onnx", types.SimpleNamespace(SpeakerEmbeddingExtractorConfig=lambda **k: k, SpeakerEmbeddingExtractor=Extractor))
    monkeypatch.setattr(speaker, "download", lambda: None)
    monkeypatch.setattr(speaker, "_extractor", None)
    assert speaker.embed(np.zeros(800)).tolist() == pytest.approx([0.6, 0.8]) and speaker.extractor() is speaker.extractor()
    assert len([m for m in made if isinstance(m, dict)]) == 1


def test_a_check_that_cannot_be_read_counts_as_wanted(monkeypatch, tmp_path):
    monkeypatch.setattr(speaker, "PROFILE", tmp_path / "p.json")
    assert not speaker.check_wanted()
    for content, want in (("{", True), ("[]", True), ('{"check": false}', False), ('{"check": true}', True)):
        (tmp_path / "p.json").write_text(content)
        assert speaker.check_wanted() is want, content


@pytest.mark.parametrize("args, says", [([], "enroll"), (["enroll"], "not enough")])
def test_speaker_from_the_command_line(args, says, tmp_path):
    r = subprocess.run([sys.executable, str(ROOT / "speaker.py"), *args], capture_output=True, text=True, env={**os.environ, "VOICE_DATA": str(tmp_path)})
    assert says in r.stdout + r.stderr


def test_learning_and_testing_from_the_command_line(monkeypatch, capsys, tmp_path):
    import faster_whisper.audio
    files = []
    for n in range(3):
        (tmp_path / f"jobs/{n}").mkdir(parents=True)
        files.append(tmp_path / f"jobs/{n}/input.wav")
        files[-1].write_bytes(beep(2.0, 16000))
    monkeypatch.setenv("VOICE_DATA", str(tmp_path))
    monkeypatch.setenv("VOICE_SPEAKER_MODEL", "none")
    monkeypatch.setattr(faster_whisper.audio, "decode_audio", lambda *_, **__: np.sin(np.arange(32000) / 5).astype(np.float32))
    stream = types.SimpleNamespace(accept_waveform=lambda *_: None, input_finished=lambda: None)
    it = types.SimpleNamespace(create_stream=lambda: stream, compute=lambda _: [1.0, 0.0])
    monkeypatch.setitem(sys.modules, "sherpa_onnx", types.SimpleNamespace(SpeakerEmbeddingExtractorConfig=lambda **k: k, SpeakerEmbeddingExtractor=lambda _: it))
    monkeypatch.setattr(sys, "argv", ["speaker.py", "enroll"])
    try:
        runpy.run_path(str(ROOT / "speaker.py"), run_name="__main__")
        monkeypatch.setattr(sys, "argv", ["speaker.py", "test", str(files[0])])
        runpy.run_path(str(ROOT / "speaker.py"), run_name="__main__")
    finally:
        for p in ("speaker-profile.json",):
            assert not (ROOT / p).exists()
    out = capsys.readouterr().out
    assert '"samples": 3' in out and "1.0" in out


# ------------------------------------------------------------------ meetings

def test_the_model_for_meetings_is_checked(monkeypatch, tmp_path):
    def pack(content):
        out = io.BytesIO()
        with tarfile.open(fileobj=out, mode="w") as t:
            info = tarfile.TarInfo("sherpa-onnx-pyannote-segmentation-3-0/model.onnx")
            info.size = len(content)
            t.addfile(info, io.BytesIO(content))
        return out.getvalue()
    monkeypatch.setattr(speakers.urllib.request, "urlopen", lambda *_, **__: io.BytesIO(pack(b"model")))
    with pytest.raises(RuntimeError, match="not the expected file"):
        speakers.model(tmp_path)
    assert not list(tmp_path.rglob("*.onnx"))
    monkeypatch.setattr(speakers, "MODEL_SHA256", hashlib.sha256(b"model").hexdigest())
    path = speakers.model(tmp_path)
    monkeypatch.setattr(speakers.urllib.request, "urlopen", broken)
    assert speakers.model(tmp_path) == path and path.read_bytes() == b"model"

    class Session:
        def __init__(self, file, *_, **__):
            assert file == str(path)

        def get_inputs(self):
            return [types.SimpleNamespace(name="x")]

        def run(self, _, given):
            return [[given["x"].shape]]
    monkeypatch.setitem(sys.modules, "onnxruntime", types.SimpleNamespace(SessionOptions=types.SimpleNamespace, InferenceSession=Session))
    assert speakers.network(tmp_path)(np.zeros(10)) == (1, 1, 10)


def test_no_sample_of_next_to_nothing(tmp_path):
    assert samples.louder(np.zeros(3, np.float32)).size == 3
    (tmp_path / "transcript.json").write_text("{}")
    assert not samples.save(tmp_path, 1, 1, tmp_path / "a.wav") and not (tmp_path / "a.wav").exists()


def test_an_agent_may_only_do_what_the_box_knows(tmp_path):
    wishes = do.Wishes(tmp_path)
    wishes.open({"source": "box", "can": 2}, "owner", False)   # a box from before the dictations
    assert wishes.ask("open.dictations") == do.NO["update"] and wishes.ask("open.home") is None
