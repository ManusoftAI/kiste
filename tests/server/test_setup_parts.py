"""What `kiste setup`, `box`, `update` and `check` do step by step: downloads, checksums, programs. The network is a dictionary."""
import hashlib
import io
import json
import subprocess
import sys
import tarfile
import types
import urllib.error
import zipfile
from pathlib import Path

import pytest

from conftest import ROOT
from kiste import agent_setup, check, doctor, service, setup, update, usb
from kiste.adapters.brain import _openai_setup
from kiste.settings import Settings
from kiste.terminal import Ask, Stop
from test_install import QUIET, answer, place  # noqa: F401


# ------------------------------------------------------------------ this computer

def test_how_others_reach_this_computer(monkeypatch):
    monkeypatch.setattr(setup.socket, "gethostname", lambda: "kiste.fritz.box")
    monkeypatch.setattr(setup.Path, "exists", lambda _: True)
    assert setup.address(1) == "http://kiste.local:1"
    monkeypatch.setattr(setup.Path, "exists", lambda _: False)
    monkeypatch.setattr(setup, "number", lambda port: f"http://10.0.0.1:{port}")
    assert setup.address(1) == "http://10.0.0.1:1", "nobody answers for the name"
    monkeypatch.setattr(setup, "number", lambda _: "")
    assert "<address of this computer>" in setup.address(1)
    monkeypatch.setattr(setup.sys, "platform", "darwin")
    monkeypatch.setattr(setup.subprocess, "run", lambda *_, **__: types.SimpleNamespace(stdout="My-Mac\n"))
    assert setup.address(1) == "http://My-Mac.local:1"


def test_without_a_network(monkeypatch):
    class Nowhere:
        def __enter__(self):
            return self

        def __exit__(self, *_):
            pass

        def connect(self, _):
            raise OSError
    monkeypatch.setattr(setup.socket, "socket", lambda *_: Nowhere())
    assert setup.number(1) == ""


def test_the_firewall_is_only_a_matter_of_windows(monkeypatch):
    setup.reachable(None, 1)   # would fail if it asked something


def test_who_listens(monkeypatch):
    monkeypatch.setattr(setup.subprocess, "run", lambda *_, **__: types.SimpleNamespace(stdout="p12\ncpython3\nf3\np40\ncnode\n"))
    assert setup.who_listens(1) == "python3 (12), node (40)"

    def slow(*_, **__):
        raise subprocess.TimeoutExpired("lsof", 20)
    monkeypatch.setattr(setup.subprocess, "run", slow)
    assert setup.who_listens(1) == ""
    assert 0.5 < setup.memory_gb() < 5000


# ------------------------------------------------------------------ downloads

@pytest.fixture
def web(monkeypatch, tmp_path):
    """`web[address]` is what curl gets there. Everything goes into tmp_path."""
    pages = {}

    def run(*cmd, **_):
        assert cmd[0] == "curl", cmd
        url = next(c for c in cmd if c.startswith("https:"))
        if url not in pages:
            raise subprocess.CalledProcessError(22, cmd)
        Path(cmd[cmd.index("-o") + 1]).write_bytes(pages[url])
    monkeypatch.setattr(setup, "run", run)
    monkeypatch.setattr(setup, "ROOT", tmp_path)
    return pages


def packed(kind, name, content):
    out = io.BytesIO()
    if kind == "zip":
        with zipfile.ZipFile(out, "w") as z:
            z.writestr(f"pocket/{name}", content)
    else:
        with tarfile.open(fileobj=out, mode="w:gz") as t:
            info = tarfile.TarInfo(f"pocket/{name}")
            info.size = len(content)
            t.addfile(info, io.BytesIO(content))
    return out.getvalue()


@pytest.mark.parametrize("system, machine, file, name", [
    ("linux", "x86_64", "x86_64-unknown-linux-gnu.tar.gz", "pocket-tts"), ("linux", "aarch64", "aarch64-unknown-linux-gnu.tar.gz", "pocket-tts"),
    ("darwin", "arm64", "aarch64-apple-darwin.tar.gz", "pocket-tts"), ("win32", "AMD64", "x86_64-pc-windows-msvc.zip", "pocket-tts.exe")])
def test_the_natural_voice_is_downloaded(web, monkeypatch, tmp_path, system, machine, file, name):
    monkeypatch.setattr(setup.sys, "platform", system)
    monkeypatch.setattr(setup, "WINDOWS", system == "win32")
    monkeypatch.setattr(setup.platform, "machine", lambda: machine)
    full = setup.POCKET_FILE.format(file)
    content = packed("zip" if file.endswith("zip") else "tar", name, b"the program")
    web[f"{setup.POCKET}/{full}"] = content
    web[f"{setup.POCKET}/SHA256SUMS"] = f"{'0' * 64}  {full}\n".encode()
    with pytest.raises(Stop, match="damaged"):
        setup.get_pocket()
    assert not (tmp_path / "bin").exists()
    web[f"{setup.POCKET}/SHA256SUMS"] = f"{hashlib.sha256(content).hexdigest()} *{full}\n".encode()
    setup.get_pocket()
    target = tmp_path / "bin" / name
    assert target.read_bytes() == b"the program" and target.stat().st_mode & 0o111
    web.clear()
    setup.get_pocket()   # it is there, nothing is loaded


def test_the_small_voice_and_the_ears(monkeypatch, tmp_path):
    ran = []

    def run(*cmd, **more):
        ran.append(cmd)
        if "--download-dir" in cmd:
            folder = Path(cmd[cmd.index("--download-dir") + 1])
            for end in (".onnx", ".onnx.json"):
                (folder / f"{cmd[-1]}{end}").write_text("voice")
    monkeypatch.setattr(setup, "ROOT", tmp_path)
    monkeypatch.setattr(setup, "run", run)
    setup.get_piper("de")
    setup.get_piper("de")
    assert len(ran) == 1 and sorted(p.name for p in (tmp_path / "models/piper").iterdir()) == ["de.onnx", "de.onnx.json"]
    setup.get_ears("whisper")
    assert ran[-1][-1] == "whisper"


def test_a_natural_voice_that_runs_already_is_not_loaded(monkeypatch, tmp_path):
    monkeypatch.setattr(setup, "listening", lambda _: True)
    monkeypatch.setattr(setup.subprocess, "run", lambda *_, **__: pytest.fail("nothing to load"))
    assert setup.load_pocket(Settings({"KISTE_TTS": "pocket"}, tmp_path))


def test_listening(tmp_path):
    import socket
    with socket.create_server(("127.0.0.1", 0)) as s:
        there = Settings({"KISTE_POCKET_URL": f"http://127.0.0.1:{s.getsockname()[1]}"}, tmp_path)
        assert setup.listening(there)
    assert not setup.listening(there)


# ------------------------------------------------------------------ kiste setup, the ways that end early

def test_wrong_options(place, capsys, monkeypatch):  # noqa: F811
    for args, says in ((["--language", "fr"], "docs/extend.md"), (["--brain", "nobody"], "does not exist"), (["--program", "/no/thing"], "is not a program")):
        assert setup.main(["--yes", *args, *QUIET]) == 1 and says in capsys.readouterr().err
    monkeypatch.setattr(setup.shutil, "disk_usage", lambda _: types.SimpleNamespace(free=1 << 30))
    assert setup.main(["--yes"]) == 1 and "6 GB" in capsys.readouterr().err


def test_what_breaks_is_named(place, capsys, monkeypatch):  # noqa: F811
    for error, says in ((OSError("disk full"), "disk full"), (subprocess.CalledProcessError(1, ["/usr/bin/curl"]), "curl failed")):
        def broken(*_, error=error):
            raise error
        monkeypatch.setattr(setup, "get_piper", broken)
        assert setup.main(["--yes", *QUIET]) == 1
        err = capsys.readouterr().err
        assert says in err and "kiste setup again" in err


def test_a_server_that_does_not_come_up(place, capsys, monkeypatch):  # noqa: F811
    """Without the autostart it is started here, tried out and ended again."""
    ended = []

    class Program:
        def __init__(self, cmd, **_):
            self.cmd = cmd

        def terminate(self):
            ended.append(self.cmd[-1])

        def wait(self):
            pass
    monkeypatch.setattr(setup.subprocess, "Popen", Program)
    monkeypatch.setattr(setup.Client, "healthy", lambda _: False)
    monkeypatch.setattr(setup.Client, "wait_healthy", lambda *_: False)
    monkeypatch.setattr(service, "autostart", lambda: types.SimpleNamespace(available=lambda: False, installed=list))
    assert setup.main(["--yes", "--voice", "small", "--no-test"]) == 1
    assert "kiste doctor" in capsys.readouterr().err and ended == ["--alone"]


@pytest.mark.parametrize("job, says", [({"status": "done", "answer": "Paris."}, "Paris."), ({"status": "error", "error": "no brain"}, "no brain")])
def test_the_first_question(place, capsys, monkeypatch, job, says):  # noqa: F811
    asked, played = [], []
    monkeypatch.setattr(setup.Client, "ask", lambda _self, text, _s: asked.append(text) or job)
    monkeypatch.setattr(setup.Client, "play", lambda _self, job: played.append(job))
    assert setup.main(["--yes", "--no-autostart", "--language", "en"]) == 0
    assert asked == ["What is the capital of France?"] and says in capsys.readouterr().out and bool(played) == ("answer" in job)


def test_everything_that_can_follow(place, monkeypatch, capsys):  # noqa: F811
    """On a Mac: autostart, awake, box, iPhone, app."""
    from kiste import app, phone
    did = []
    auto = types.SimpleNamespace(available=lambda: True, installed=list, install=lambda programs, env, awake: did.append(("autostart", awake)))
    monkeypatch.setattr(service, "autostart", lambda: auto)
    monkeypatch.setattr(setup.sys, "platform", "darwin")
    monkeypatch.setattr(phone, "possible", lambda _: True)
    for module, name in ((app, "app"), (phone, "phone"), (usb, "box")):
        monkeypatch.setattr(module, "main", lambda _, name=name: did.append(name))
    monkeypatch.setattr("builtins.input", lambda prompt: "y" if "[" in prompt and "/" in prompt else "")
    assert setup.main(["--no-test", "--language", "en", "--name", "A", "--folder", str(place.home / "n"), "--port", "10050"]) == 0
    assert did == [("autostart", True), "app", "box", "phone"] and place.read()["port"] == 10050
    assert "allow it" in capsys.readouterr().out


def test_a_command_of_somebody_else_stays(place, monkeypatch):  # noqa: F811
    file = place.home / ".local/bin/kiste"
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_text("#!/bin/sh\necho another kiste\n")
    assert setup.put_command() == f"cd {place.root} && .venv/bin/python -m kiste" and "another" in file.read_text()


# ------------------------------------------------------------------ agents

def test_programs_and_folders(tmp_path, monkeypatch, capsys):
    monkeypatch.setenv("HOME", str(tmp_path))
    agent_setup.run(sys.executable, "-c", "pass")
    with pytest.raises(subprocess.CalledProcessError):
        agent_setup.run(sys.executable, "-c", "raise SystemExit(1)")
    (tmp_path / ".local/bin").mkdir(parents=True)
    (tmp_path / ".local/bin/my-agent").write_text("#!/bin/sh\n")
    (tmp_path / ".local/bin/my-agent").chmod(0o755)
    assert agent_setup.program("my-agent") == str(tmp_path / ".local/bin/my-agent") and agent_setup.program("nobody-has-this") == ""
    assert agent_setup.about_folder("it's mine")[0] == str(tmp_path / "it's mine")
    assert agent_setup.about_folder("My\\ Notes")[0] == str(tmp_path / "My Notes")


def test_a_folder_that_cannot_be_made(tmp_path, monkeypatch, capsys):
    monkeypatch.setenv("HOME", str(tmp_path))
    real, tries = Path.mkdir, []

    def mkdir(self, *a, **k):
        tries.append(self)
        if len(tries) == 1:
            raise OSError(28, "No space left on device")
        real(self, *a, **k)
    monkeypatch.setattr(Path, "mkdir", mkdir)
    answer(monkeypatch, str(tmp_path / "a"), str(tmp_path / "b"))
    assert agent_setup.choose_folder(Ask(False), types.SimpleNamespace(folder=None), "") == str(tmp_path / "b")
    assert "No space" in capsys.readouterr().out
    tries.clear()
    with pytest.raises(Stop, match="No space"):
        agent_setup.choose_folder(Ask(True), types.SimpleNamespace(folder=str(tmp_path / "c")), "")


def agent(**more):
    return agent_setup.AgentProgram(brain="my-agent", title="My Agent", command="my-agent", website="example.org", login="login", status="status", **more)


def test_an_agent_that_cannot_be_installed(tmp_path, monkeypatch):
    monkeypatch.setattr(agent_setup, "ROOT", tmp_path)
    monkeypatch.setattr(agent_setup, "program", lambda _: "")
    assert agent().offers() == [] and agent(installer="https://x", needs="Node").offers()[0].note == "gets installed now, Node"
    with pytest.raises(Stop, match="example.org"):
        agent().questions(Ask(True), types.SimpleNamespace(program=""), Settings({}, tmp_path), "my-agent")
    monkeypatch.setattr(agent_setup, "run", lambda *_: None)
    with pytest.raises(Stop, match="not in ~/.local/bin"):
        agent(installer="https://x").prepare(Ask(True), Settings({}, tmp_path))


def test_logging_in(tmp_path, monkeypatch):
    ran = []
    monkeypatch.setattr(agent_setup.AgentProgram, "logged_in", lambda *_: False)
    monkeypatch.setattr(agent_setup.subprocess, "run", lambda cmd, **_: ran.append(cmd))
    assert agent().prepare(Ask(False), Settings({"KISTE_MY_AGENT_PROGRAM": "/bin/my-agent"}, tmp_path)) == {} and ran == [["/bin/my-agent", "login"]]


def test_doctor_looks_at_the_agent(tmp_path, monkeypatch):
    monkeypatch.setattr(agent_setup.AgentProgram, "logged_in", lambda *_: True)
    env = {"KISTE_MY_AGENT_PROGRAM": sys.executable, "KISTE_MY_AGENT_FOLDER": str(tmp_path / "gone")}
    with pytest.raises(Stop, match="does not exist"):
        agent().check(Settings(env, tmp_path))
    assert agent().check(Settings({**env, "KISTE_MY_AGENT_FOLDER": str(tmp_path)}, tmp_path)) == f"my-agent, works in {tmp_path}"
    assert agent().resume(Settings(env, tmp_path), "s") is None


def test_a_brain_without_a_terminal(tmp_path):
    with pytest.raises(Stop, match="cannot go on in the terminal"):
        agent_setup.go_on(Settings({"KISTE_BRAIN": "openai-compatible"}, tmp_path), "s", [])


def test_models_at_an_address(monkeypatch):
    class Page(io.BytesIO):
        status = 200
    seen = []

    def urlopen(says):
        def call(request, timeout):
            seen.append(request)
            if isinstance(says, Exception):
                raise says
            return Page(says)
        return call
    for says, want in ((b'{"data": [{"id": "qwen"}, {"id": "nomic-embed"}]}', (200, ["qwen"])), (b"<html>", (404, [])), (b'{"x": 1}', (404, [])),
                       (OSError(), (0, [])), (urllib.error.HTTPError("u", 401, "no", {}, None), (401, []))):
        monkeypatch.setattr(_openai_setup.urllib.request, "urlopen", urlopen(says))
        assert _openai_setup.models_at("http://x/v1", "key") == want
    assert seen[0].full_url == "http://x/v1/models" and seen[0].headers["Authorization"] == "Bearer key"


# ------------------------------------------------------------------ autostart

def test_autostart_of_this_system(monkeypatch, capsys, tmp_path):
    monkeypatch.setenv("HOME", str(tmp_path))
    monkeypatch.setattr(service.sys, "platform", "linux")
    assert isinstance(service.autostart(), service.Systemd) and not service.quiet("/no/such/program")
    monkeypatch.setattr(service.sys, "platform", "darwin")
    mac = service.autostart()
    assert isinstance(mac, service.Launchd) and mac.available()
    monkeypatch.setattr(service, "quiet", lambda *_: True)
    monkeypatch.setattr(service.time, "sleep", lambda _: None)
    assert mac.running() and service.Systemd().running() and service.Systemd().available()
    with pytest.raises(RuntimeError, match="does not stop"):
        mac._stop("server")


def test_logs(monkeypatch, capsys):
    here = types.SimpleNamespace(installed=list, log_command=lambda: ["tail"])
    monkeypatch.setattr(service, "autostart", lambda: here)
    assert service.logs([]) == 1 and "in the window" in capsys.readouterr().out
    here.installed = lambda: ["server"]
    monkeypatch.setattr(service.subprocess, "run", lambda cmd: types.SimpleNamespace(returncode=len(cmd)))
    assert service.logs([]) == 1
    assert service.Systemd().log_command()[0] == "journalctl"


def test_uninstall_takes_the_command_with_it(monkeypatch, tmp_path, capsys):
    monkeypatch.setenv("HOME", str(tmp_path))
    monkeypatch.setattr(service, "autostart", lambda: types.SimpleNamespace(uninstall=lambda: None))
    file = tmp_path / ".local/bin/kiste"
    file.parent.mkdir(parents=True)
    file.write_text("another")
    assert service.uninstall([]) == 0 and file.exists(), "that is not ours"
    file.write_text(f"cd {service.ROOT}")
    assert service.uninstall([]) == 0 and not file.exists() and "conversations" in capsys.readouterr().out


# ------------------------------------------------------------------ kiste update

def test_own_changes_that_do_not_fit(tmp_path, monkeypatch, capsys):
    (tmp_path / ".git").mkdir()
    monkeypatch.setattr(update, "ROOT", tmp_path)
    ran = []

    def git(*args):
        ran.append(args)
        if args == ("rebase", "-q", "origin/main"):
            raise RuntimeError("CONFLICT in a.py")
        return {"status": "", "rev-parse": "abc", "branch": "own"}.get(args[0], "")
    monkeypatch.setattr(update, "git", git)
    assert update.main([]) == 1 and "CONFLICT" in capsys.readouterr().out and ("rebase", "--abort") in ran

    def offline(*_):
        raise RuntimeError("no network")
    monkeypatch.setattr(update, "git", offline)
    assert update.main([]) == 1 and "no network" in capsys.readouterr().err


def test_git_says_why_not(tmp_path, monkeypatch):
    monkeypatch.setattr(update, "ROOT", tmp_path)
    with pytest.raises(RuntimeError, match="(?i)not a git repository|git"):
        update.git("log")


# ------------------------------------------------------------------ kiste box

def test_finding_the_box(monkeypatch, capsys, tmp_path):
    found = iter(([], [], ["/dev/ttyACM0"]))
    monkeypatch.setattr(usb, "ports", lambda: next(found))
    monkeypatch.setattr(usb.time, "sleep", lambda _: None)
    monkeypatch.setattr(usb.os, "access", lambda *_: True)
    assert usb.find_port(5) == "/dev/ttyACM0" and "USB cable" in capsys.readouterr().out
    monkeypatch.setattr(usb, "ports", lambda: ["/dev/ttyACM0"])
    monkeypatch.setattr(usb.os, "access", lambda *_: False)
    with pytest.raises(Stop, match="dialout"):
        usb.find_port()
    monkeypatch.setattr(usb, "ports", list)
    with pytest.raises(Stop, match="No box found"):
        usb.find_port(0)
    monkeypatch.undo()
    monkeypatch.setattr(usb.glob, "glob", lambda pattern: [pattern])
    assert usb.ports() == ["/dev/cu.usbmodem*", "/dev/ttyACM*"]


def test_which_firmware(tmp_path, monkeypatch):
    monkeypatch.setattr(usb, "ROOT", tmp_path)
    s = Settings({"KISTE_FIRMWARE_DIR": str(tmp_path / "dist")}, tmp_path)
    monkeypatch.setattr(usb, "newest", lambda _: False)
    with pytest.raises(Stop, match="box/build.sh"):
        usb.flash_folder(s)
    monkeypatch.setattr(usb, "newest", lambda _: True)
    (tmp_path / "dist/flash").mkdir(parents=True)
    (tmp_path / "dist/flash/flash_args").touch()
    assert usb.flash_folder(s) == tmp_path / "dist/flash"
    (tmp_path / "box/firmware/build").mkdir(parents=True)
    (tmp_path / "box/firmware/build/flash_args").touch()
    assert usb.flash_folder(s) == tmp_path / "box/firmware/build", "one you have built yourself comes first"


def test_an_answer_of_the_box_in_pieces(monkeypatch):
    class Line:
        def __init__(self, *pieces):
            self.pieces = list(pieces)

        def write(self, _):
            pass

        def read(self, _):
            return self.pieces.pop(0) if self.pieces else b""

        def close(self):
            raise OSError("unplugged")
    box = usb.Box("x")
    box.line = Line(b"log\nKIS", b'TE {"ok"', b": true}\n")
    assert box.ask({}) == {"ok": True}
    box.line = Line(b"KISTE {broken I (5) log\n")
    assert box.ask({}) is None
    box.line = Line()
    assert box.change(op="x") == "no answer"
    box.close()
    assert box.line is None


def test_waiting_for_a_report(tmp_path, monkeypatch):
    monkeypatch.setattr(usb.time, "sleep", lambda _: None)
    (tmp_path / "box.json").write_text("{")
    assert usb.wait_until_it_reports(Settings({"VOICE_DATA": str(tmp_path)}, tmp_path), 0, 0.05) is None


# ------------------------------------------------------------------ kiste check

@pytest.fixture
def mine(tmp_path, monkeypatch):
    """The folder extensions/ of somebody who tries out something."""
    monkeypatch.setenv("KISTE_EXTENSIONS", str(tmp_path / "extensions"))
    monkeypatch.setenv("VOICE_DATA", str(tmp_path / "data"))
    (tmp_path / "extensions/targets").mkdir(parents=True)
    return tmp_path / "extensions"


def test_a_target_is_shown_and_tried(mine, capsys, monkeypatch, tmp_path):
    from kiste import server
    file, head = mine / "targets/plain.toml", 'name = "a plain editor"\n[match]\nmac = ["org.plain"]\n'
    file.write_text(head)
    code, out = check.main(["target", "plain"]), capsys.readouterr().out
    assert code == 0 and "mac: programs org.plain" in out and "windows: never used" in out and "no tests" in out, out
    assert check.main(["target", "nobody"]) == 1 and "there is no target" in capsys.readouterr().out

    class Dictation:
        quick = True

        def correct(self, said, place, _seconds):
            return said.upper() + place().before, ""
    monkeypatch.setattr(server, "Server", lambda _: types.SimpleNamespace(dictation=Dictation()))
    file.write_text(head + '[[test]]\nsay = "hello"\nbefore = "Dear"\nexpect = "HELLODear"\n[[test]]\nsay = "bye"\nexpect = ["BYE"]\nnever = "bye"\n')
    code, out = check.main(["target", "plain"]), capsys.readouterr().out
    assert code == 0 and out.count("ok    ") == 2, out
    file.write_text(head + '[[test]]\nsay = "hello"\nexpect = "never said"\n')
    assert check.main(["target", "plain"]) == 1 and "NOT OK: 1 of 1 tests" in capsys.readouterr().out


def test_every_command_of_kiste_answers_help():
    r = subprocess.run([sys.executable, "-m", "kiste", "restart", "--help"], cwd=ROOT, capture_output=True, text=True)
    assert r.returncode == 0 and "Restart the running server" in r.stdout
    r = subprocess.run([sys.executable, "-m", "kiste", "nonsense"], cwd=ROOT, capture_output=True, text=True)
    assert r.returncode == 2 and "kiste setup" in r.stdout


def test_ctrl_c_ends_quietly(monkeypatch, capsys):
    from kiste import __main__ as command

    def key(_):
        raise KeyboardInterrupt
    monkeypatch.setattr(sys, "argv", ["kiste", "version"])
    monkeypatch.setattr(command.importlib, "import_module", lambda *_: types.SimpleNamespace(main=key))
    monkeypatch.chdir(ROOT)
    assert command.main() == 130


def test_one_broken_part_does_not_hide_the_others(monkeypatch):
    def broken(_):
        raise ZeroDivisionError("x")
    monkeypatch.setattr(doctor, "CHECKS", {"a": broken, "b": lambda _: "fine"})
    assert list(doctor.results(None)) == [("a", False, "ZeroDivisionError: x"), ("b", True, "fine")]


def test_the_box_of_the_release_has_to_fit(tmp_path, monkeypatch):
    def publish(sha):
        out = io.BytesIO()
        with tarfile.open(fileobj=out, mode="w:gz") as t:
            for name, content in (("kiste.bin", b"program"), ("manifest.json", json.dumps({"version": "1", "sha256": sha}).encode())):
                info = tarfile.TarInfo(name)
                info.size = len(content)
                t.addfile(info, io.BytesIO(content))
        return out.getvalue()

    def run(cmd, **_):
        content = publish("0" * 64)
        Path(cmd[cmd.index("-o") + 1]).write_bytes(hashlib.sha256(content).hexdigest().encode() if cmd[4].endswith(".sha256") else content)
        return subprocess.CompletedProcess(cmd, 0)
    monkeypatch.setattr(usb.subprocess, "run", run)
    monkeypatch.setattr(tarfile, "time", types.SimpleNamespace(time=lambda: 0), raising=False)
    with pytest.raises(Stop):
        usb.newest(tmp_path / "dist")
    assert not (tmp_path / "dist/firmware.bin").exists()

