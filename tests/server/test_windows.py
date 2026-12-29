"""kiste/windows.py and what depends on it. Most of it only runs on Windows, GitHub does that: .github/workflows/tests.yml."""
import json
import os
import re
import subprocess
import sys
import threading
import time
from pathlib import Path

import pytest

from conftest import ROOT
from kiste import agent_setup, restart, service, setup, usb
from kiste.agent_process import AgentProcess
from kiste.settings import Settings

windows = pytest.mark.skipif(os.name != "nt", reason="only on Windows")
SCRIPT = (ROOT / "install.ps1").read_bytes()


# ------------------------------------------------------------------ everywhere

def test_the_installer_can_be_read_by_an_old_powershell():
    assert max(SCRIPT) < 128, "PowerShell 5 reads other letters wrongly"
    text = SCRIPT.decode()
    assert text.rstrip().splitlines()[-1].startswith("try { Install-Kiste"), "a download that broke off does nothing"
    assert re.search(r"\$GitSum = '[0-9a-f]{64}'", text) and "ManusoftAI/kiste'" in text


def test_only_windows_restarts_through_somebody_else():
    text = Path(restart.__file__).read_text()
    assert text.index("if WINDOWS:") < text.index("os._exit(RESTART)") < text.index("os.execve")


def test_the_ears_and_voices_come_with_what_they_need():
    """A new Windows has no msvcp140.dll, and without it neither of them can be loaded."""
    text = (ROOT / "pyproject.toml").read_text()
    for name in ("certifi", "msvc-runtime", "pyserial", "tzdata", "tzlocal"):
        assert re.search(rf'"{name}[^"]*sys_platform == \'win32\'"', text), name


# ------------------------------------------------------------------ programs

def python(tmp_path, code):
    file = tmp_path / "program.py"
    file.write_text(code, encoding="utf-8")
    return [sys.executable, str(file)]


def beats(file: Path) -> bool:
    """Whether somebody still writes into it."""
    before = file.stat().st_size
    time.sleep(0.6)
    return file.stat().st_size > before


HEART = "import sys, time\nwhile True:\n    open(sys.argv[1], 'a').write('x')\n    time.sleep(0.1)\n"


def with_child(tmp_path):
    """A program that starts another one, which goes on when the first is gone."""
    (tmp_path / "heart.py").write_text(HEART)
    heart = tmp_path / "heart"
    return heart, python(tmp_path, f"import json, subprocess, sys, time\nsubprocess.Popen([sys.executable, {str(tmp_path / 'heart.py')!r}, {str(heart)!r}])\n"
                                   f"while not __import__('os').path.exists({str(heart)!r}): time.sleep(0.05)\n"
                                   "print(json.dumps({'text': 'Grüße'}, ensure_ascii=False).encode().decode('utf-8'), flush=True)\ntime.sleep(60)\n")


def test_an_agent_ends_with_everything_it_started(tmp_path):
    heart, cmd = with_child(tmp_path)
    start = time.monotonic()
    with pytest.raises(ZeroDivisionError):
        with AgentProcess(cmd, str(tmp_path), 50, env={**os.environ, "PYTHONUTF8": "1"}) as agent:
            for event in agent:
                assert event == {"text": "Grüße"} and beats(heart)
                raise ZeroDivisionError
    assert time.monotonic() - start < 20 and not beats(heart)


def test_an_agent_that_takes_too_long(tmp_path):
    heart, cmd = with_child(tmp_path)
    with AgentProcess(cmd, str(tmp_path), 4) as agent:
        list(agent)
    assert agent.timed_out.is_set() and not beats(heart)


def test_an_agent_hears_more_and_says_why_it_fails(tmp_path):
    cmd = python(tmp_path, "import json, sys\nfor line in sys.stdin: print(json.dumps({'got': line.strip()}), flush=True)\nsys.exit('kaputt')")
    with AgentProcess(cmd, str(tmp_path), 50, text="eins\n", keep_open=True) as agent:
        events = iter(agent)
        assert next(events) == {"got": "eins"}
        agent.send("zwei\n")
        assert next(events) == {"got": "zwei"}
        agent.end_input()
        assert list(events) == []
    assert agent.code == 1 and "kaputt" in agent.stderr


# ------------------------------------------------------------------ only there

@windows
def test_setup_asks_for_the_firewall(tmp_path, monkeypatch):
    """Without it the box does not reach the server, and nothing says why."""
    from kiste import windows as w
    asked, opened = [], []

    class Ask:
        yes = False

        def on(self, question, default=True):
            asked.append(question)
            return True
    monkeypatch.setattr(w, "firewall_open", lambda port: False)
    monkeypatch.setattr(w, "open_firewall", lambda port: opened.append(port) or True)
    monkeypatch.setattr(w, "write_certificates", lambda file: (_ for _ in ()).throw(setup.Stop("far enough")))
    monkeypatch.setattr(setup, "questions", lambda *_: {"place": "home", "language": "en", "brain": "claude-code"})
    monkeypatch.setattr(setup, "settings_now", lambda: Settings({"KISTE_PORT": "10050"}, root=tmp_path))
    with pytest.raises(setup.Stop, match="far enough"):
        setup.set_up(Ask(), setup.options(["--no-box"]))
    assert opened == [10050] and any("awake" in q for q in asked)


@windows
def test_certificates(tmp_path):
    from kiste import windows as w
    import certifi
    import ssl
    w.write_certificates(tmp_path / "data/all.pem")
    text = (tmp_path / "data/all.pem").read_text()
    assert certifi.contents() in text and ssl.create_default_context(cafile=str(tmp_path / "data/all.pem")).cert_store_stats()["x509_ca"] > 100

@pytest.fixture
def kiste(tmp_path, monkeypatch):
    """An installation in a folder with a difficult name, whose programs only beat. The registry is not touched."""
    import winreg
    from kiste import windows as w
    root = tmp_path / "it's Jürgen's (1) kiste"
    for folder in ("data", "install", ".venv/Scripts", "kiste"):
        (root / folder).mkdir(parents=True)
    (root / "install/autostart.pyw").write_text(f"import sys\nfrom pathlib import Path\nsys.path[0] = {str(ROOT)!r}\nfrom kiste.windows import keep\nkeep(Path({str(root)!r}), 1)\n",
                                                encoding="utf-8")
    monkeypatch.setattr(w.RunKey, "_command", lambda self: [str(Path(sys.executable).with_name("pythonw.exe")), "-X", "utf8", str(root / "install/autostart.pyw")])
    monkeypatch.setattr(w, "NAME", "Kiste Server (test)")
    it = w.RunKey(root)
    yield it
    it.bell.there(ring=True)
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, w.RUN, 0, winreg.KEY_WRITE) as key:
            winreg.DeleteValue(key, w.NAME)
    except FileNotFoundError:
        pass


def until(what, seconds=15):
    end = time.monotonic() + seconds
    while not what() and time.monotonic() < end:
        time.sleep(0.1)
    assert what()


@windows
def test_autostart(kiste, tmp_path):
    (tmp_path / "heart.py").write_text(HEART)
    hearts = [tmp_path / "a", tmp_path / "b"]
    assert kiste.installed() == [] and not kiste.running()
    kiste.install({x.name: [sys.executable, str(tmp_path / "heart.py"), str(x)] for x in hearts}, {"PATH": "C:\\x"})
    until(lambda: all(x.exists() for x in hearts))
    assert kiste.running() and kiste.installed() == ["a", "b"] and all(map(beats, hearts))
    kiste.start()   # a second one goes home at once
    kiste.install({"a": [sys.executable, str(tmp_path / "heart.py"), str(hearts[0])]}, {"PATH": "C:\\x"})
    until(lambda: beats(hearts[0]))
    assert not beats(hearts[1]), "what is not wanted any more is gone"
    kiste.uninstall()
    assert not kiste.running() and kiste.installed() == [] and not beats(hearts[0])


@windows
def test_a_program_that_ends_starts_again(kiste, tmp_path):
    from kiste.windows import RESTART
    ran = tmp_path / "ran"
    cmd = python(tmp_path, f"import os, sys\nprint(os.environ['KISTE_KEPT'], 'Grüße', flush=True)\nopen({str(ran)!r}, 'a').write('x')\nsys.exit({RESTART})")
    kiste.install({"server": cmd}, {})
    until(lambda: ran.exists() and ran.stat().st_size > 2)
    kiste.stop()
    assert "1 Grüße" in (kiste.logs / "server.log").read_text(encoding="utf-8")
    shown = subprocess.Popen(kiste.log_command(), stdout=subprocess.PIPE)
    try:
        assert "Grüße" in shown.stdout.readline().decode("utf-8")
    finally:
        shown.kill()


@windows
def test_a_file_can_be_replaced_while_it_is_read(tmp_path):
    """job.json is read by the box and written by the server at the same time. Without patience one of them failed."""
    file, over, wrong = tmp_path / "job.json", threading.Event(), []

    def read():
        while not over.is_set():
            try:
                json.loads(file.read_text())
            except Exception as e:
                wrong.append(e)
            time.sleep(0.001)
    file.write_text("{}")
    readers = [threading.Thread(target=read) for _ in range(3)]
    for t in readers:
        t.start()
    try:
        for n in range(300):
            (tmp_path / "tmp").write_text(json.dumps({"n": n}))
            (tmp_path / "tmp").replace(file)
    finally:
        over.set()
        for t in readers:
            t.join()
    assert not wrong and json.loads(file.read_text()) == {"n": 299}


@windows
def test_what_the_computer_says():
    from kiste import windows as w
    assert 1 < w.memory_gb() < 5000 and isinstance(w.on_mains(), bool) and not w.firewall_open(1)
    assert w.powershell("'Grüße ' + " + w.quoted("it's")) == "Grüße it's"
    assert w.command_lines("nobody.exe") == []
    mine = subprocess.Popen([sys.executable, "-c", "import time; time.sleep(30)", "a b", "xyz"])
    try:
        assert any("xyz" in args for args in w.command_lines("python.exe"))
    finally:
        mine.kill()


@windows
def test_the_command(tmp_path, monkeypatch):
    from kiste import windows as w
    root = tmp_path / "100% Jürgens kiste"
    (root / ".venv/Scripts").mkdir(parents=True)
    paths = []
    monkeypatch.setattr(w, "add_to_path", paths.append)
    monkeypatch.setattr(setup, "ROOT", root)
    monkeypatch.setattr(service, "ROOT", root)
    monkeypatch.setattr(Path, "home", lambda: tmp_path)
    assert setup.put_command() == "kiste" and paths == [tmp_path / ".local/bin"]
    file = tmp_path / ".local/bin/kiste.cmd"
    said = subprocess.run(["cmd", "/c", str(file), "version"], capture_output=True, encoding="oem").stderr
    assert "path" in said.lower() or "pfad" in said.lower(), said   # it found the folder, there just is no python in it
    assert "%* & exit /b" in file.read_text(encoding="oem"), "kiste uninstall deletes the file while cmd reads it"
    assert str(root).replace("%", "%%") in file.read_text(encoding="oem")


@windows
def test_folders_and_programs(tmp_path, monkeypatch):
    assert agent_setup.about_folder(f'"{tmp_path}\\My Notes"')[0] == str(tmp_path / "My Notes")
    (tmp_path / ".local/bin").mkdir(parents=True)
    (tmp_path / ".local/bin/claude.exe").write_bytes(b"x")
    monkeypatch.setattr(Path, "home", lambda: tmp_path)
    monkeypatch.setenv("PATH", "C:\\nothing")
    assert Path(agent_setup.program("claude")) == tmp_path / ".local/bin/claude.exe"
    env = service.environment(Settings({"KISTE_CLAUDE_CODE_PROGRAM": "C:\\x y\\claude.exe"}, root=tmp_path))
    assert env["PATH"].split(";")[0] == "C:\\x y" and "C:\\nothing" in env["PATH"]


@windows
def test_no_box():
    assert isinstance(usb.ports(), list)
    assert usb.Box("COM250").ask({"op": "state"}, 0.2) is None
