"""Building the shortcut, voice-resume, measuring with ping."""
import importlib.util
import json
import os
import re
import subprocess
import sys
import time
from pathlib import Path
from types import SimpleNamespace

import pytest

from kiste import box as box_module
from kiste.api import create_app

ROOT = Path(__file__).resolve().parents[2]


@pytest.fixture
def shortcut():
    spec = importlib.util.spec_from_file_location("build_shortcut", ROOT / "shortcut/build_shortcut.py")
    m = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(m)
    return m


def test_shortcut_uses_existing_routes_and_fields(shortcut, w):
    routes = [re.compile("^" + re.sub(r"\{\w+\}", "[^/]+", r.path) + "$") for r in create_app(w.server).routes]
    answer = {"id", "status", "answer", "transcript", "ready", "part", "more", "url", "text"}
    for name, src in shortcut.SOURCES.items():
        paths = re.findall(r'"\{server\}(/[^"?]+)', src)
        assert len(paths) == 2
        for path in paths:
            assert any(r.match(path) for r in routes), f"{name}: {path}"
        assert set(re.findall(r'getValue\(@job, "(\w+)"\)', src)) <= answer
        assert src.count("{") == src.count("}")


@pytest.fixture
def built(shortcut, tmp_path, monkeypatch):
    """Builds with the given arguments, returns the sources that Cherri got."""
    def build(*args):
        seen = []

        def cherri(cmd, check, cwd):
            seen.append(Path(cmd[1]).read_text())
            (Path(cwd) / f"{Path(cmd[1]).stem}_unsigned.shortcut").write_text("x")
        monkeypatch.setattr(shortcut, "BASE", tmp_path)
        monkeypatch.setattr(shortcut.subprocess, "run", cherri)
        monkeypatch.setattr("sys.argv", ["x", *args, str(tmp_path / "out")])
        shortcut.main()
        assert len(seen) == 2 and not any("SERVER" in s or "TOKEN\"" in s or "SETUP" in s for s in seen)
        return seen
    return build


def test_shortcut_with_token(shortcut, built, tmp_path):
    (tmp_path / ".env").write_text("X=1\nVOICE_TOKEN=geheim\n")
    assert all('@token = text("geheim")' in s and "#question" not in s for s in built())
    for f in tmp_path.glob("out/*-unsigned.shortcut"):
        assert f.stat().st_mode & 0o077 == 0, "contains the token: only the owner may read it"
    (tmp_path / ".env").write_text("")
    with pytest.raises(SystemExit):
        shortcut.token()


def test_shortcut_for_everybody_asks(built, tmp_path, monkeypatch):
    (tmp_path / ".env").write_text("KISTE_TOKEN=geheim\n")
    monkeypatch.setenv("KISTE_URL", "http://my-computer:10041")
    for s in built("--ask"):
        assert s.count("#question") == 1 and "geheim" not in s and "my-computer" not in s


def test_voice_resume(tmp_path):
    """Starts Claude with the remembered session; without one nothing happens."""
    (tmp_path / "data").mkdir()
    (tmp_path / "voice-resume").write_text((ROOT / "voice-resume").read_text())
    (tmp_path / "kiste").symlink_to(ROOT / "kiste")
    (tmp_path / "config").mkdir()
    (tmp_path / "my brain").mkdir()
    (tmp_path / "config/kiste.toml").write_text('[claude_code]\nfolder = "my brain"\n')
    (tmp_path / "claude").write_text('#!/bin/sh\npwd >&2; echo "$@"\n')
    for f in ("voice-resume", "claude"):
        (tmp_path / f).chmod(0o755)
    env = {**os.environ, "PATH": f"{tmp_path}:{os.environ['PATH']}"}
    run = lambda: subprocess.run([str(tmp_path / "voice-resume"), "--x"], env=env, capture_output=True, text=True)
    assert run().returncode == 1 and run().stdout == "" and run().stderr == "There is no voice conversation to continue.\n"
    (tmp_path / "data/state.json").write_text(json.dumps({"session_id": "abc"}))
    assert run().stdout.split() == ["--resume", "abc", "--x"] and run().stderr.strip().endswith("/my brain")
    # macOS brings a python3 that is too old: the one of the server is used
    (tmp_path / ".venv/bin").mkdir(parents=True)
    (tmp_path / ".venv/bin/python").symlink_to(sys.executable)
    (tmp_path / "python3").write_text("#!/bin/sh\nexit 1\n")
    (tmp_path / "python3").chmod(0o755)
    assert run().stdout.split() == ["--resume", "abc", "--x"]


class Stop(Exception):
    pass


def test_ping_log(w, monkeypatch):
    """Gaps with beginning and end, summary, silence when falling asleep."""
    clock = SimpleNamespace(t=1000.0)
    replies = [True, False, False, True, False]

    def sleep(s):
        clock.t += max(s, 0.01)
        if clock.t > 1000 + 130:
            raise Stop

    def ping(_cmd, **_):
        ok = replies.pop(0) if replies else False
        return SimpleNamespace(stdout="64 bytes: time=12.5 ms" if ok else "")
    monkeypatch.setattr(box_module, "time", SimpleNamespace(monotonic=lambda: clock.t, sleep=sleep, time=time.time))
    monkeypatch.setattr(box_module.subprocess, "run", ping)
    w.box._seen = {"ip": "1.2.3.4", "t": 1000.0}
    with pytest.raises(Stop):
        w.box.ping_loop()
    text = next(w.box.log_dir.glob("ping-*.log")).read_text()
    assert text.count("gap begins (1.2.3.4)") == 2 and "gap over after 4 s" in text
    assert "gap until the end" in text and "rtt_median=12ms" in text
