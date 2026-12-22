"""Disturbances: broken files, dying processes, full disk. The service must go on."""
import subprocess
import json
import threading
import time
import uuid
from pathlib import Path

import pytest

from kiste.adapters.brain import _claude, claude_code
from kiste.contracts import BrainError, Done, Say, Turn
from kiste.settings import Settings
from test_api import api, upload  # noqa: F401
from test_conversation import fake_claude, run


def broken_job(w, content):
    i = str(uuid.uuid4())
    w.jobs.dir(i).mkdir()
    (w.jobs.dir(i) / "job.json").write_text(content)
    return i


@pytest.mark.parametrize("content", ["", "{", "[]", "null", "\x00\x00"])
def test_broken_job_file(api, content):  # noqa: F811
    i = broken_job(api.w, content)
    assert api.w.jobs.load(i) is None
    good = upload(api).json()
    assert [j["id"] for j in api.get("/api/jobs").json()] == [good["id"]]
    assert api.get(f"/api/jobs/{i}").status_code == 404
    assert [j["id"] for j in api.w.jobs.all()] == [good["id"]], "does not disturb the next start either"


@pytest.mark.parametrize("content", ["", "{", "[]", "null"])
def test_broken_state_file_starts_new_conversation(w, content):
    w.state.file.write_text(content)
    assert w.ask()["status"] == "done" and w.state.load()["session_id"] == "sitzung-1"


def test_worker_survives_everything(w, monkeypatch):
    real, seen = w.pipeline.process, []

    def process(i):
        seen.append(i)
        if len(seen) == 1:
            raise OSError("No space left on device")
        real(i)
    monkeypatch.setattr(w.pipeline, "process", process)
    bad, good = w.new_job(transcript="x"), w.new_job(transcript="x")
    for i in (bad, good):
        w.pipeline.queue.put(i)
    threading.Thread(target=w.pipeline.work, daemon=True).start()
    assert w.jobs.wait(good, 5)["status"] == "done" and w.jobs.load(bad)["error"] == w.lang.FAILED


def test_empty_recording_is_refused(api):  # noqa: F811
    r = api.post("/api/ask", files={"audio": ("a.wav", b"", "audio/wav")})
    assert r.status_code == 400 and not list(api.w.jobs.folder.iterdir())


def test_long_question_fits_into_the_box(api):  # noqa: F811
    api.w.heard = "Wörter " * 3000
    api.w.answer = ["Antwort " * 1000]
    j = upload(api, source="box").json()
    r = api.get(f"/api/jobs/{j['id']}/next?after=0")
    assert r.json()["transcript"].startswith("Wörter") and len(r.json()["transcript"]) == 500
    assert r.json()["answer"] is None and r.json()["text"].startswith("Antwort")
    phone = upload(api, source="iphone").json()
    assert len(api.get(f"/api/jobs/{phone['id']}/next?after=0").json()["answer"]) > 5000


def test_brief_list(api):  # noqa: F811
    j = upload(api, source="box").json()
    full, brief = (api.get("/api/jobs", params={"brief": b}).json()[0] for b in (0, 1))
    assert full["answer"] and full["transcript"]
    assert brief["answer"] is None and brief["transcript"] is None
    assert [brief[k] for k in ("id", "who", "source", "created")] == [j["id"], "owner", "box", j["created"]]


# ---- Claude-Prozess

def alive(marker):
    import subprocess
    return subprocess.run(["pgrep", "-f", marker], capture_output=True).returncode == 0


def test_timeout_kills_tools_too(tmp_path):
    """A tool that hangs used to keep the output open, and the service went on waiting."""
    t = time.monotonic()
    with pytest.raises(BrainError):
        list(run(fake_claude(tmp_path, "sleep 31.4159 &\nwait\n"), 0.3))
    assert time.monotonic() - t < 5 and not alive("sleep 31.4159")


def test_failure_while_speaking_stops_claude(w, tmp_path, monkeypatch):
    """Disk full while reading out: do not let the model go on in the background."""
    line = json.dumps({"type": "assistant", "message": {"content": [{"type": "text", "text": "Eins."}]}})
    cmd = fake_claude(tmp_path, f"echo '{line}'\nsleep 27.1828\n")
    w.owner.brain.ask = lambda _turn: run(cmd, 60)
    real = w.jobs.update

    def full_disk(job_id, **fields):
        if fields.get("answer") == "Eins.":
            raise OSError("No space left on device")
        return real(job_id, **fields)
    monkeypatch.setattr(w.jobs, "update", full_disk)
    t = time.monotonic()
    assert w.ask()["error"] == w.lang.FAILED
    assert time.monotonic() - t < 5 and not alive("sleep 27.1828")


def script(w, *turns):
    """The brain answers with these events one after the other; errors are raised."""
    seen, turns = [], list(turns)

    def ask(turn):
        seen.append(turn)
        for event in turns.pop(0):
            if isinstance(event, Exception):
                raise event
            yield event
    w.owner.brain.ask = ask
    return seen


GONE = "No conversation found with session ID: weg"


def test_vanished_session_starts_over(w):
    w.state.save({"session_id": "weg", "last_used": time.time()})
    seen = script(w, [_claude.error(GONE)], [Say("Ja."), Done("neu")])
    assert w.ask()["answer"] == "Ja." and [t.session for t in seen] == ["weg", None]
    assert w.state.load()["session_id"] == "neu"


def claude(tmp_path, program, **env):
    return claude_code.create(Settings({"VOICE_DATA": str(tmp_path), "VOICE_CLAUDE_BIN": program,
                                        "VOICE_BRAIN_DIR": str(tmp_path), **env}))


def test_vanished_session_as_claude_reports_it(tmp_path):
    """Real output of `claude -p x --resume <unknown>`: exit 1, no `result`, text in `errors`."""
    gone = json.dumps({"type": "result", "subtype": "error_during_execution", "is_error": True, "errors": [GONE]})
    (program,) = fake_claude(tmp_path, f"echo '{gone}'; exit 1\n")
    with pytest.raises(BrainError) as e:
        list(claude(tmp_path, program).ask(Turn("Hallo", session="weg")))
    assert e.value.kind == "session_lost"


def test_other_errors_are_not_retried(w):
    w.state.save({"session_id": "s", "last_used": time.time()})
    seen = script(w, [_claude.error("usage limit reached")], [_claude.error(GONE)], [_claude.error(GONE)])
    assert w.ask()["error"] == w.lang.LIMIT and len(seen) == 1
    assert w.ask(new=True)["status"] == "error" and len(seen) == 2, "new conversation: never in a circle"


def test_session_choice(w):
    w.state.save({"session_id": "s", "last_used": time.time()})
    assert w.state.session() == "s"
    w.ask(new=True)
    assert w.turns[-1].session is None
    w.state.save({"session_id": "s", "last_used": time.time() - w.state.idle_min * 60 - 5})
    assert w.state.session() is None, "a new conversation after a long pause"


def test_fork_if_open_in_terminal(tmp_path, monkeypatch):
    brain = claude(tmp_path, "claude")
    assert "--fork-session" not in brain.command(Turn("Hallo", session="s"), "s")
    monkeypatch.setattr(claude_code, "open_in_terminal", lambda _s: True)
    assert "--fork-session" in brain.command(Turn("Hallo", session="s"), "s")
    assert "--fork-session" not in brain.command(Turn("Hallo"), "neu")
    assert brain.command(Turn("- milk", session="s"), "s")[-2:] == ["--", "- milk"], "what was said is never an option"


def test_open_in_terminal_ignores_other_processes():
    assert claude_code.open_in_terminal(str(uuid.uuid4())) is False


def test_open_in_terminal_on_a_mac(monkeypatch):
    """There is no /proc, `ps` lists the programs."""
    class NoProc(type(Path())):
        def exists(self):
            return False
    monkeypatch.setattr(claude_code, "Path", NoProc)
    def running(line):
        monkeypatch.setattr(claude_code.subprocess, "run", lambda *a, **k: subprocess.CompletedProcess(a, 0, line + "\n", ""))
        return claude_code.open_in_terminal("abc")
    assert running("/Users/x/.local/bin/claude --resume abc")
    assert not running("/Users/x/.local/bin/claude -p Hallo --resume abc")
    assert not running("vim abc")


@pytest.mark.parametrize("text,limit", [("API Error: 429 Too Many", True), ("Datei 14290 fehlt", False),
                                        ("You've hit your limit", True), ("limit reached", True), ("kaputt", False)])
def test_limit_message(text, limit):
    assert (_claude.error(text).kind == "limit") == limit


def test_one_missing_model_does_not_stop_the_others(w, monkeypatch, caplog):
    """Fresh computer without the files of the fallback voice: nothing else was loaded after it."""
    class Missing:
        def load(self):
            raise FileNotFoundError("voice.onnx")
    loaded = []
    w.server.stt, w.server.voice.fallback = Missing(), Missing()
    monkeypatch.setattr("speaker.extractor", lambda: loaded.append("speaker"))
    w.server.load_models()
    assert loaded == ["speaker"] and "voice.onnx" in caplog.text


def test_silence_is_no_crash_in_the_log(w, caplog):
    """Every recording without words left a traceback."""
    w.heard = ""
    assert w.ask()["error"] == w.lang.NOT_UNDERSTOOD
    assert "Traceback" not in caplog.text and not [r for r in caplog.records if r.levelname == "ERROR"]
