"""The commands on the computer of the server, `kiste ask`, `doctor`, `phone`, `box`, `serve`, against a server that really listens."""
import json
import os
import socket
import subprocess
import sys
import threading
import time
import types
import urllib.error
from datetime import datetime, timedelta, timezone

import pytest
import uvicorn

from conftest import ROOT
from kiste import client, connect, doctor, phone, registry, restart, serve, service, terminal, usb
from kiste.api import create_app
from kiste.client import Client
from kiste.settings import Settings


@pytest.fixture
def live(w, monkeypatch):
    """The server of the world on a real port. `live.env` is what .env would hold."""
    threading.Thread(target=w.pipeline.work, daemon=True).start()
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    server = uvicorn.Server(uvicorn.Config(create_app(w.server), host="127.0.0.1", port=port, log_level="error", lifespan="off"))
    thread = threading.Thread(target=server.run, daemon=True)
    thread.start()
    while not server.started:
        time.sleep(0.01)
    env = {"KISTE_PORT": str(port), "KISTE_TOKEN": "t", "KISTE_LANGUAGE": "en", "VOICE_DATA": str(w.server.settings.data)}
    for k, v in env.items():
        monkeypatch.setenv(k, v)
    yield types.SimpleNamespace(w=w, port=port, env=env, settings=Settings(env, ROOT), client=Client(Settings(env, ROOT)))
    server.should_exit = True
    thread.join(5)


@pytest.fixture
def nobody(tmp_path, monkeypatch):
    """The same, but no server runs."""
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    for k, v in {"KISTE_PORT": str(port), "KISTE_TOKEN": "t", "KISTE_LANGUAGE": "en", "VOICE_DATA": str(tmp_path)}.items():
        monkeypatch.setenv(k, v)
    return Settings(os.environ, ROOT)


# ------------------------------------------------------------------ kiste ask

def test_ask(live, capsys, monkeypatch):
    played = []
    monkeypatch.setattr(client, "WINDOWS", False)   # which has a player of its own
    monkeypatch.setattr(client.shutil, "which", lambda name: f"/bin/{name}" if name == "ffplay" else None)
    monkeypatch.setattr(client.subprocess, "run", lambda cmd, **_: played.append((cmd[1], os.path.getsize(cmd[-1]) > 200)))
    assert client.main(["What", "time?"]) == 0
    assert capsys.readouterr().out == "Es ist drei Uhr.\n" and played == [("-nodisp", True)]
    assert live.w.calls[-1][1].endswith("What time?")
    monkeypatch.setattr(client.shutil, "which", lambda _: None)   # nothing that plays: the text is enough
    live.w.error = RuntimeError("broken")
    live.w.answer = []
    assert client.main(["Again?"]) == 1 and capsys.readouterr().out.strip()


def test_ask_waits_longer_than_one_call(live, monkeypatch):
    release = live.w.gate = threading.Event()
    real = live.client.get
    asked = []

    def get(path, *a, **k):
        asked.append(path)
        if len(asked) == 2:
            release.set()
        return real(path.replace("wait=50", "wait=0" if len(asked) == 1 else "wait=5"), *a, **k)
    monkeypatch.setattr(live.client, "get", get)
    assert live.client.ask("slow")["answer"] and asked[0].startswith("/api/ask") and asked[1].startswith("/api/jobs/")


def test_ask_says_what_is_wrong(live, nobody, capsys, monkeypatch):
    assert client.main([]) == 2 and "kiste ask" in capsys.readouterr().out
    assert client.main(["x"]) == 1 and "kiste doctor" in capsys.readouterr().err
    c = Client(nobody)
    assert not c.healthy() and c.version() is None
    monkeypatch.setattr(client.time, "sleep", lambda _: None)
    assert not c.wait_healthy(0.05)
    monkeypatch.setenv("KISTE_PORT", str(live.port))
    monkeypatch.setenv("KISTE_TOKEN", "wrong")
    assert client.main(["x"]) == 1 and "token" in capsys.readouterr().err


def test_what_the_client_knows(live):
    c = live.client
    assert c.healthy() and c.accepted() and c.version()[0].isdigit() and c.wait_healthy(1)
    stranger = Client(Settings({**live.env, "KISTE_TOKEN": "wrong"}, ROOT))
    assert stranger.healthy() and not stranger.accepted() and stranger.version() is None


# ------------------------------------------------------------------ kiste doctor

@pytest.fixture
def well(live, tmp_path, monkeypatch):
    """A server where everything is fine."""
    monkeypatch.setattr(doctor, "ROOT", tmp_path)
    (tmp_path / "config").mkdir()
    (tmp_path / "config/kiste.toml").write_text('language = "en"\n')
    (tmp_path / ".env").write_text("KISTE_TOKEN=t\n")
    (tmp_path / ".env").chmod(0o600)
    (tmp_path / "voice.onnx").write_text("")
    monkeypatch.setattr(registry, "setup_of", lambda *_: types.SimpleNamespace(check=lambda _: "answers"))
    monkeypatch.setattr(service, "autostart", lambda: types.SimpleNamespace(installed=lambda: ["server"]))
    monkeypatch.setattr(doctor.shutil, "disk_usage", lambda _: types.SimpleNamespace(free=50 << 30))
    live.env |= {"KISTE_PIPER_VOICE": str(tmp_path / "voice.onnx"), "KISTE_CONFIG": str(tmp_path / "config")}
    live.root = tmp_path
    live.look = lambda name, **more: next((ok, text) for n, ok, text in doctor.results(Settings({**live.env, **more}, tmp_path)) if n == name)
    return live


def test_everything_is_fine(well, capsys, monkeypatch):
    for k, v in well.env.items():
        monkeypatch.setenv(k, v)
    monkeypatch.setattr(doctor, "Settings", lambda env: Settings(env, well.root))
    assert doctor.main([]) == 0, capsys.readouterr().out
    out = capsys.readouterr().out
    assert "Everything is fine." in out and "runs, starts with the computer" in out and "none has reported yet" in out and "50 GB free" in out


def test_settings_that_nobody_can_read(monkeypatch, capsys):
    def broken(_):
        raise ValueError("line 3")
    monkeypatch.setattr(doctor, "Settings", broken)
    assert doctor.main([]) == 1 and "Settings: line 3" in capsys.readouterr().out


def test_token(well):
    assert well.look("Token") == (True, "is set")
    assert "every request is refused" in well.look("Token", KISTE_TOKEN="")[1]
    (well.root / ".env").chmod(0o644)
    if os.name != "nt":   # no such rights there
        assert well.look("Token") == (False, "others on this computer can read .env: chmod 600 .env")


def test_typing_mistakes(well):
    (well.root / "config/kiste.toml").write_text('langauge = "en"\n')
    ok, text = well.look("Settings")
    assert not ok and "langauge" in text
    (well.root / "config/kiste.toml").unlink()
    assert "kiste setup" in well.look("Settings")[1]


def test_the_model_says_why_not(well, monkeypatch):
    def check(_):
        raise terminal.Stop("not logged in")
    monkeypatch.setattr(registry, "setup_of", lambda *_: types.SimpleNamespace(check=check))
    assert well.look("Language model") == (False, "not logged in")
    monkeypatch.setattr(registry, "setup_of", lambda *_: None)
    assert well.look("Language model", KISTE_BRAIN="mine") == (True, "mine")


def test_voice(well, monkeypatch, tmp_path):
    import speaker
    assert well.look("Voice") == (True, "piper")
    assert "is missing" in well.look("Voice", KISTE_PIPER_VOICE="/nowhere.onnx")[1]
    assert "Pocket TTS does not answer" in well.look("Voice", KISTE_TTS="pocket", KISTE_POCKET_URL="http://127.0.0.1:1")[1]
    assert well.look("Voice", KISTE_TTS="pocket", KISTE_POCKET_URL=f"http://127.0.0.1:{well.port}") == (True, "pocket")
    monkeypatch.setattr(speaker, "PROFILE", tmp_path / "none")
    assert "Learn my voice" in well.look("Voice", KISTE_SPEAKER_CHECK="on")[1]


def test_server_and_limits(well, nobody, monkeypatch):
    assert "another token" in well.look("Server", KISTE_TOKEN="wrong")[1]
    monkeypatch.setattr(service, "autostart", lambda: types.SimpleNamespace(installed=list))
    assert well.look("Server") == (True, "runs, but does not start with the computer: kiste setup")
    well.w.server.usage = lambda _refresh: {"limits": [{"label": "5 h", "used": 0.25}, {"label": "week", "used": None}]}
    assert well.look("Limits") == (True, "5 h 25%")
    well.w.server.usage = lambda _refresh: {"limits": [{"label": "5 h", "used": 1.0}]}
    assert well.look("Limits") == (False, "used up: 5 h")
    well.w.server.usage = lambda _refresh: {}
    assert well.look("Limits") == (True, "none known")
    gone = str(nobody.int("port", 0))
    assert "does not answer" in well.look("Server", KISTE_PORT=gone)[1]
    assert well.look("Limits", KISTE_PORT=gone) == (True, "unknown, the server does not run")


def test_box_and_room(well, monkeypatch):
    seen = {"version": "1.0", "ip": "10.0.0.7", "seen": (datetime.now(timezone.utc) - timedelta(minutes=5)).isoformat(), "reset": "sw"}
    file = well.settings.data / "box.json"
    file.write_text(json.dumps(seen))
    dist = well.root / "dist"
    assert well.look("Box", KISTE_FIRMWARE_DIR=str(dist)) == (True, "version 1.0 at 10.0.0.7, last seen 5 min ago")
    dist.mkdir()
    (dist / "manifest.json").write_text('{"version": "1.1"}')
    assert "It gets 1.1" in well.look("Box", KISTE_FIRMWARE_DIR=str(dist))[1]
    file.write_text(json.dumps({**seen, "reset": "panic"}))
    ok, text = well.look("Box")
    assert not ok and "crashed (panic)" in text
    monkeypatch.setattr(doctor.shutil, "disk_usage", lambda _: types.SimpleNamespace(free=1 << 30))
    assert well.look("Disk") == (False, "only 1.0 GB free")


# ------------------------------------------------------------------ kiste phone

@pytest.fixture
def phone_here(live, monkeypatch):
    monkeypatch.setattr(phone, "sign", lambda _: None)
    monkeypatch.setattr(phone, "address", lambda port: f"http://kiste.local:{port}")
    monkeypatch.setattr(phone, "picture", lambda _: "PICTURE")
    monkeypatch.setattr(phone, "fancy", lambda: True)
    return live


@pytest.mark.parametrize("job, says", [({"answer": "Three.", "transcript": "What time?"}, "is set up"), ({"error": "no brain"}, "no brain"), (None, "")])
def test_phone_waits_for_the_first_question(phone_here, capsys, monkeypatch, job, says):
    monkeypatch.setattr(phone, "first_question", lambda *_: job)
    monkeypatch.setattr(sys.stdout, "isatty", lambda: True)
    monkeypatch.setenv("NO_COLOR", "1")
    assert phone.main([]) == 0
    out = capsys.readouterr().out
    assert "PICTURE" in out and f"http://kiste.local:{phone_here.port}/phone#t" in out and says in out


def test_phone_ends(phone_here, capsys, monkeypatch):
    monkeypatch.setattr(sys.stdout, "isatty", lambda: True)
    def key(*_):
        raise KeyboardInterrupt
    monkeypatch.setattr(phone, "first_question", key)
    assert phone.main([]) == 0

    def cannot(_):
        raise terminal.Stop("not signed")
    monkeypatch.setattr(phone, "sign", cannot)
    assert phone.main([]) == 1 and "not signed" in capsys.readouterr().err


def test_no_phone_has_asked_in_time(live, monkeypatch):
    monkeypatch.setattr(phone.time, "sleep", lambda _: None)
    assert phone.first_question(live.client, "2020-01-01T00:00:00+00:00", 0.1) is None


def test_ctrl_c_in_connect(live, monkeypatch, capsys):
    def key(*_):
        raise KeyboardInterrupt
    monkeypatch.setattr("builtins.input", key)
    assert connect.main([]) == 1


# ------------------------------------------------------------------ kiste box

@pytest.fixture
def cable(live, monkeypatch, tmp_path):
    """A box on the cable. `did` is what was done to it."""
    it = types.SimpleNamespace(did=[], yes="y", place=0, seen={"version": "2.0"}, live=live)
    monkeypatch.setattr(usb, "ports", lambda: ["/dev/null"])
    monkeypatch.setattr("builtins.input", lambda _: it.yes)
    monkeypatch.setattr(usb, "flash_folder", lambda _: tmp_path)
    for name in ("erase", "flash", "restore"):
        monkeypatch.setattr(usb, name, lambda *a, name=name: it.did.append(name) or 0)

    def give(_ask, _box, _settings, target):
        it.did.append("settings")
        it.target = target
        return it.place
    monkeypatch.setattr(usb, "give_settings", give)
    monkeypatch.setattr(usb, "wait_until_it_reports", lambda *_: it.seen)
    return it


def test_a_new_box(cable, capsys):
    assert usb.main([]) == 0 and cable.did == ["flash", "settings"]
    out = capsys.readouterr().out
    assert "version 2.0" in out and "Learn my voice" in out
    cable.did.clear()
    assert usb.main(["--erase"]) == 0 and cable.did == ["erase", "flash", "settings"] and "--restore" in capsys.readouterr().out
    cable.did.clear()
    assert usb.main(["--settings"]) == 0 and cable.did == ["settings"] and "tap Settings" in capsys.readouterr().out
    cable.did.clear()
    assert usb.main(["--firmware"]) == 0 and cable.did == ["flash"]
    cable.did.clear()
    assert usb.main(["--restore"]) == 0 and cable.did == ["restore"]


def test_no_means_no(cable, capsys):
    cable.yes = "n"
    assert usb.main([]) == 1 and cable.did == [] and "Nothing was changed" in capsys.readouterr().out


def test_it_does_not_report(cable, capsys):
    cable.seen = None
    assert usb.main([]) == 1 and "2.4 GHz" in capsys.readouterr().out
    cable.place = 2
    assert usb.main([]) == 0 and "as number 3" in capsys.readouterr().out


def test_a_box_for_another_server(cable, capsys, monkeypatch):
    monkeypatch.setattr(usb, "another_server", lambda _ask, address: usb.Target(address, "x", "work"))
    assert usb.main(["--server", "http://there:1", "--erase"]) == 0 and cable.target.url == "http://there:1"
    assert "It connects to http://there:1 now" in capsys.readouterr().out


@pytest.mark.parametrize("error, says", [(subprocess.CalledProcessError(1, "esptool"), "left key"), (EOFError(), "terminal"), (terminal.Stop("no way"), "no way")])
def test_what_goes_wrong_is_said(cable, capsys, monkeypatch, error, says):
    def broken(*_):
        raise error
    monkeypatch.setattr(usb, "flash", broken)
    assert usb.main(["--firmware"]) == 1 and says in capsys.readouterr().err


def test_another_server_is_tried_first(live, monkeypatch):
    url = f"http://127.0.0.1:{live.port}"
    assert (usb.answers(url, "/health"), usb.answers(url, "/api/jobs", "wrong"), usb.answers("http://127.0.0.1:1", "/health"), usb.answers("nonsense", "/")) == (200, 401, 0, 0)
    monkeypatch.setattr("builtins.input", lambda _: "2")
    assert usb.another_server(terminal.Ask(False), f"{url}#t") == usb.Target(url, "t", "work")
    monkeypatch.setattr("getpass.getpass", lambda _: "t")
    assert usb.another_server(terminal.Ask(False), f"127.0.0.1:{live.port}/") == usb.Target(url, "t", "work"), "without a token it asks for it"
    with pytest.raises(terminal.Stop, match="does not accept"):
        usb.another_server(terminal.Ask(False), f"{url}#wrong")
    with pytest.raises(terminal.Stop, match="No Kiste Server"):
        usb.another_server(terminal.Ask(False), "127.0.0.1:1")


def test_the_server_has_to_run(nobody, live, monkeypatch, capsys):
    usb.needs_server(live.settings)
    assert not capsys.readouterr().out
    monkeypatch.setattr(Client, "wait_healthy", lambda *_: True)
    usb.needs_server(nobody)
    assert "kiste serve" in capsys.readouterr().out
    monkeypatch.setattr(Client, "wait_healthy", lambda *_: False)
    with pytest.raises(terminal.Stop, match="kiste doctor"):
        usb.needs_server(nobody)


# ------------------------------------------------------------------ kiste serve, kiste restart

def test_serve(live, monkeypatch, tmp_path, capsys):
    ran = []
    monkeypatch.setattr(uvicorn, "run", lambda app, **k: ran.append((app, k["port"])))
    monkeypatch.setenv("KISTE_TTS", "piper")
    assert serve.main(["--alone"]) == 0 and serve.main([]) == 0 and ran == [("app:app", live.port)] * 2
    assert serve.taken(live.port) and not serve.taken(1)
    monkeypatch.setattr(serve, "ROOT", tmp_path)
    monkeypatch.setattr(service, "ROOT", tmp_path)
    s = Settings({"KISTE_TTS": "pocket", "KISTE_POCKET_URL": "http://127.0.0.1:1"}, tmp_path)
    with serve.voice(s) as nothing:
        assert nothing is None and "kiste setup" in capsys.readouterr().out
    (tmp_path / "bin").mkdir()
    (tmp_path / "bin/pocket-tts").write_text("#!/bin/sh\nexec sleep 30\n")
    (tmp_path / "bin/pocket-tts").chmod(0o755)
    with serve.voice(s) as started:
        assert started.poll() is None
    assert started.poll() is not None, "it ends with the server"


def test_restart_replaces_the_program(live, monkeypatch):
    server = live.w.server
    restart.flag(server.settings).touch()
    idle = iter((3, 99))
    monkeypatch.setattr(restart.time, "sleep", lambda _: None)
    monkeypatch.setattr(server.pipeline, "idle_s", lambda: next(idle))

    class Gone(Exception):
        pass

    def become(program, argv, env):
        raise Gone(program, argv, env)
    monkeypatch.setattr(restart.os, "execve", become)
    with pytest.raises(Gone) as gone:
        restart.watch(server)
    assert gone.value.args == (sys.executable, sys.orig_argv, server.settings.env)
    assert not restart.flag(server.settings).exists(), "otherwise it would restart for ever"


def test_an_error_of_the_server_reaches_the_client(live):
    with pytest.raises(urllib.error.HTTPError):
        live.client.get("/api/jobs/00000000-0000-0000-0000-000000000000")
