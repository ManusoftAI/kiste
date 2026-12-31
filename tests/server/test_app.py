"""Installing the app: install/app.sh with a Mac that is only played, and kiste/app.py."""
import hashlib
import json
import subprocess
import tarfile
import tomllib
from pathlib import Path

import pytest

from conftest import ROOT
from kiste import app
from kiste.settings import Settings

SCRIPT = (ROOT / "install/app.sh").read_text()
ID = app.ID


@pytest.fixture
def mac(tmp_path):
    home, stubs, web, log = tmp_path / "my home", tmp_path / "stubs", tmp_path / "web", tmp_path / "log"
    for d in (home, stubs, web):
        d.mkdir()
    for name, text in {"uname": 'case "$1" in -s) echo Darwin;; *) echo "${MACHINE:-arm64}";; esac', "sw_vers": 'echo "${VERSION:-15.1}"', "id": "echo 501",
                       "plutil": 'for f; do :; done; cat "$f"', "codesign": 'for d; do :; done; [ ! -e "$d/broken" ]',
                       "open": f'echo "open $1" >> "{log}"', "sleep": "exit 0",
                       "pgrep": f'[ -e "{tmp_path}/open" ] && {{ [ ! -s "{tmp_path}/open" ] || rm "{tmp_path}/open"; }}'}.items():
        (stubs / name).write_text(f"#!/bin/sh\n{text}\n")
        (stubs / name).chmod(0o755)

    class Mac:
        target = home / "Applications/Kiste.app"
        is_open = tmp_path / "open"   # empty: it stays open, with something in it: until it is asked for the second time
        package = web / "kiste-app.tar.gz"

        @staticmethod
        def publish(text, name=ID, broken=False):
            d = tmp_path / f"build {text}/Kiste.app/Contents"
            d.mkdir(parents=True)
            (d / "Info.plist").write_text(name)
            (d / "text").write_text(text)
            if broken:
                (d.parent / "broken").touch()
            with tarfile.open(Mac.package, "w:gz") as t:
                t.add(d.parent, "Kiste.app")
            (web / "kiste-app.tar.gz.sha256").write_text(f"{hashlib.sha256(Mac.package.read_bytes()).hexdigest()}  kiste-app.tar.gz\n")

        @staticmethod
        def install(*args, script=SCRIPT, **env):
            r = subprocess.run(["bash", "-s", "--", *args], input=script, capture_output=True, text=True, cwd=tmp_path, env={
                "HOME": str(home), "PATH": f"{stubs}:/usr/bin:/bin", "KISTE_APP": f"file://{Mac.package}", "KISTE_APP_FOLDER": str(home / "Applications"), **env})
            opened = log.read_text().splitlines() if log.exists() else []
            log.unlink(missing_ok=True)
            assert not [p.name for p in (home / "Applications").glob(".*")], "nothing is left behind"
            return r.returncode, r.stdout + r.stderr, opened

        @staticmethod
        def has():
            return (Mac.target / "Contents/text").read_text() if Mac.target.exists() else None
    return Mac


def test_install_again_and_a_newer_one(mac):
    mac.publish("one")
    assert mac.install()[::2] == (0, [f"open {mac.target}"]) and mac.has() == "one"
    code, said, opened = mac.install()
    assert code == 0 and "up to date" in said and opened
    assert mac.install("--quiet") == (0, "", [])
    mac.publish("two")
    assert mac.install("--quiet")[::2] == (0, []) and mac.has() == "two"


def test_an_open_app_is_never_closed(mac):
    mac.publish("one")
    mac.install()
    mac.publish("two")
    mac.is_open.touch()
    code, said, _ = mac.install("--quiet")
    assert code == 0 and "kiste app" in said and mac.has() == "one"
    code, said, _ = mac.install()
    assert code == 1 and "still open" in said and mac.has() == "one"
    mac.is_open.write_text("x")
    code, said, opened = mac.install()
    assert code == 0 and "Quit it" in said and mac.has() == "two" and opened


def test_what_is_wrong_is_not_installed(mac):
    assert mac.install("--quiet")[:2] == (0, "")   # an update of the server without a new app
    assert "no app to download" in mac.install()[1]
    mac.publish("one")
    mac.install()
    for text, more, says in (("other", {"name": "com.example"}, "not the app"), ("damaged", {"broken": True}, "not the app")):
        mac.publish(text, **more)
        code, said, opened = mac.install()
        assert code == 1 and says in said and mac.has() == "one" and not opened
    mac.publish("two")
    mac.package.write_bytes(mac.package.read_bytes()[:-9])
    code, said, _ = mac.install()
    assert code == 1 and "damaged" in said and mac.has() == "one"


def test_something_else_with_this_name_stays(mac):
    (mac.target / "Contents").mkdir(parents=True)
    (mac.target / "Contents/Info.plist").write_text("com.example.box")
    mac.publish("one")
    code, said, _ = mac.install()
    assert code == 1 and "something else" in said and not (mac.target / "Contents/text").exists()


@pytest.mark.parametrize("env, ok", [({"VERSION": "14.1.1"}, False), ({"VERSION": "14.2"}, True), ({"VERSION": "26.0"}, True), ({"MACHINE": "x86_64"}, False)])
def test_which_macs(mac, env, ok):
    mac.publish("one")
    assert (mac.install(**env)[0] == 0) == ok == (mac.has() == "one")


def test_a_broken_download_of_the_script_does_nothing(mac):
    mac.publish("one")
    for n in range(0, SCRIPT.rindex('main "$@"'), 211):
        assert mac.install(script=SCRIPT[:n])[2] == [] and mac.has() is None, n


def test_connected_with_this_server(tmp_path, monkeypatch):
    monkeypatch.setenv("HOME", str(tmp_path))
    app.connect(Settings({"KISTE_TOKEN": "t", "KISTE_PORT": "10050", "KISTE_PLACE": "work"}, root=tmp_path))
    file = app.notes() / "connect.json"
    assert json.loads(file.read_text()) == {"name": "", "place": "work", "link": {"url": "http://127.0.0.1:10050", "token": "t"}}
    assert file.stat().st_mode & 0o777 == 0o600


@pytest.fixture
def windows(tmp_path, monkeypatch):
    class Windows:
        web, there, is_open, ran = {}, False, False, []

        @staticmethod
        def publish(content, of=None):
            Windows.web = {app.SETUP: content, f"{app.SETUP}.sha256": hashlib.sha256(of or content).hexdigest().encode() + b"  kiste-setup.exe\n"}

        @staticmethod
        def run(cmd, **_):
            if cmd[0] == "curl":
                url, to = next(c for c in cmd if c.startswith("https:")), cmd[cmd.index("-o") + 1]
                if url not in Windows.web:
                    return subprocess.CompletedProcess(cmd, 22)
                Path(to).write_bytes(Windows.web[url])
            else:
                Windows.ran.append((Path(cmd[0]).read_bytes(), *cmd[1:]))
                Windows.there = True
            return subprocess.CompletedProcess(cmd, 0)
    Windows.ran.clear()
    monkeypatch.setenv("APPDATA", str(tmp_path))
    monkeypatch.setattr(app, "WINDOWS", True)
    monkeypatch.setattr(app, "installed", lambda: Windows.there)
    monkeypatch.setattr(app, "is_open", lambda: Windows.is_open)
    monkeypatch.setattr(app, "subprocess", type("", (), {"run": Windows.run, "DEVNULL": subprocess.DEVNULL}))
    return Windows


def test_the_same_on_windows(windows, capsys):
    assert app.get("--quiet") == 0 and not capsys.readouterr().out   # an update of the server without a new app
    assert app.get() == 1 and "no app" in capsys.readouterr().out
    windows.publish(b"one")
    assert app.get() == 0 and windows.ran == [(b"one",)]
    assert app.get("--quiet") == 0 and len(windows.ran) == 1
    windows.publish(b"two")
    windows.is_open = True
    assert app.get("--quiet") == 0 and app.get() == 1 and len(windows.ran) == 1 and "Quit" in capsys.readouterr().out   # it may be recording
    windows.is_open = False
    assert app.get("--quiet") == 0 and windows.ran[1:] == [(b"two", "/S")]
    windows.publish(b"thr", of=b"three")
    assert app.get() == 1 and "damaged" in capsys.readouterr().out and len(windows.ran) == 2


def test_the_app_has_the_version_and_the_name_of_the_server():
    assert tomllib.loads((ROOT / "client/Cargo.toml").read_text())["workspace"]["package"]["version"] == \
        tomllib.loads((ROOT / "pyproject.toml").read_text())["project"]["version"]
    assert json.loads((ROOT / "client/desktop/tauri.conf.json").read_text())["identifier"] == ID and f"ID={ID}\n" in SCRIPT


@pytest.mark.parametrize("platform, windows, code, says", [("linux", False, 1, "kiste connect app"), ("darwin", False, 0, "Accessibility"), ("win32", True, 0, "Ctrl, Alt and K")])
def test_the_command_on_each_system(monkeypatch, capsys, platform, windows, code, says):
    done = []
    monkeypatch.setattr(app.sys, "platform", platform)
    monkeypatch.setattr(app, "WINDOWS", windows)
    monkeypatch.setattr(app, "connect", done.append)
    monkeypatch.setattr(app, "get", lambda *_: 0)
    monkeypatch.setenv("KISTE_LANGUAGE", "en")
    assert app.main([]) == code and says in capsys.readouterr().out and len(done) == (platform != "linux")
    monkeypatch.setattr(app, "get", lambda *_: 7)   # it did not work, so nothing about keys
    assert app.main([]) == (1 if platform == "linux" else 7)


def test_what_can_break_on_windows(windows, monkeypatch, capsys):
    windows.publish(b"one")
    assert app.get() == 0 and app.get() == 0 and "up to date" in capsys.readouterr().out
    del windows.web[app.SETUP]
    windows.web[f"{app.SETUP}.sha256"] = b"0  kiste-setup.exe\n"
    assert app.get() == 1 and "broke off" in capsys.readouterr().out
    windows.publish(b"two")
    run = windows.run
    monkeypatch.setattr(app, "subprocess", type("", (), {"DEVNULL": subprocess.DEVNULL, "run": lambda cmd, **k: run(cmd, **k) if cmd[0] == "curl" else subprocess.CompletedProcess(cmd, 3)}))
    assert app.get() == 3 and (app.notes() / "installed").read_text() == hashlib.sha256(b"one").hexdigest()   # so the next time it is tried again
