"""An agent changes the server it is talking through: kiste/restart.py."""
import json
import os
import subprocess
import sys
import time

import pytest

from conftest import ROOT
from kiste import restart
from kiste.settings import Settings


def ask_for_restart(tmp_path, toml=""):
    (tmp_path / "kiste.toml").write_text(toml)
    env = {**os.environ, "KISTE_CONFIG": str(tmp_path), "KISTE_DATA": str(tmp_path / "data")}
    return subprocess.run([sys.executable, "-m", "kiste.restart"], cwd=ROOT, env=env, capture_output=True, text=True)


@pytest.mark.parametrize("toml", ['brain = "nobody"', "[speaker", '[speaker]\ncheck = "maybe"'])
def test_no_restart_into_something_broken(tmp_path, toml):
    r = ask_for_restart(tmp_path, toml)
    assert r.returncode == 1 and "NOT OK" in r.stdout and not (tmp_path / "data/restart").exists()


def test_restart_is_asked_for(tmp_path):
    r = ask_for_restart(tmp_path)
    assert r.returncode == 0 and (tmp_path / "data/restart").exists(), r.stderr


def test_never_during_a_question(w):
    assert w.pipeline.idle_s() >= 0
    w.pipeline.queue.put("x")
    assert w.pipeline.idle_s() == 0
    w.pipeline.queue.get()   # taken by the worker, not finished
    assert w.pipeline.idle_s() == 0


PROGRAM = """
import json, os, sys, time, types
sys.path.insert(0, sys.argv[1])
from pathlib import Path
from kiste import restart
from kiste.settings import Settings
runs, restart.IDLE_S = Path(sys.argv[2]) / "runs", 0
settings = Settings.from_environment()
with runs.open("a") as f:
    f.write(json.dumps([os.getpid(), settings.str("token"), sys.argv[3:]]) + chr(10))
if len(runs.read_text().splitlines()) == 1:
    restart.watch(types.SimpleNamespace(settings=settings, pipeline=types.SimpleNamespace(idle_s=lambda: 1)))
"""


def test_the_new_program_takes_the_place_of_the_old_one(tmp_path):
    """Same process, so systemd, launchd or a terminal do not notice, same arguments, and the token is still known."""
    env = {**os.environ, "KISTE_DATA": str(tmp_path), "KISTE_TOKEN": "secret"}
    (tmp_path / "program.py").write_text(PROGRAM)
    restart.flag(Settings(env)).touch()
    subprocess.run([sys.executable, str(tmp_path / "program.py"), str(ROOT), str(tmp_path), "--port", "1"], env=env, timeout=20)
    first, second = map(json.loads, (tmp_path / "runs").read_text().splitlines())
    assert first == second and first[1:] == ["secret", ["--port", "1"]] and not (tmp_path / "restart").exists()


def test_an_old_wish_does_not_restart_the_new_server(w, monkeypatch):
    monkeypatch.setattr("kiste.server.threading.Thread", lambda **_: type("T", (), {"start": lambda self: None})())
    monkeypatch.setattr(w.pipeline, "start", lambda: None)
    flag = restart.flag(w.server.settings)
    flag.touch()
    w.server.start()
    assert not flag.exists() and time.monotonic() > 0
