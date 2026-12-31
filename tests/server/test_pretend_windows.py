"""kiste/windows.py and every `if WINDOWS` without Windows: its system calls, registry and programs are fakes that remember. Whether
the real Windows does what is asked of it: test_windows.py, on GitHub."""
import ctypes
import json
import os
import runpy
import subprocess
import sys
import types
from pathlib import Path

import pytest

from kiste import __main__ as command, _runtime, agent_process, agent_setup, app, client, restart, serve, service, settings, setup, terminal, update, usb, windows
from kiste.adapters.brain import claude_code
from kiste.settings import Settings
from kiste.terminal import Ask

pytestmark = pytest.mark.skipif(os.name == "nt", reason="there it is real: test_windows.py")


class Kernel:
    """kernel32: every function exists, returns what `says` says, otherwise 1, and is written down. An event exists while somebody holds it."""

    def __init__(self):
        self.calls, self.says, self.events, self.rung = [], {}, set(), False

    def __getattr__(self, name):
        def call(*args):
            self.calls.append((name, *args))
            if name in self.says:
                value = self.says[name]
                return value(*args) if callable(value) else value
            return 1
        call.restype = None
        self.__dict__[name] = call
        return call

    def names(self):
        return [c[0] for c in self.calls]


class Registry(types.ModuleType):
    HKEY_CURRENT_USER, KEY_READ, KEY_WRITE, REG_SZ, REG_EXPAND_SZ = "HKCU", 1, 2, 1, 2

    def __init__(self):
        super().__init__("winreg")
        self.keys = {}

    class Key:
        def __init__(self, values):
            self.values = values

        def __enter__(self):
            return self

        def __exit__(self, *_):
            pass

    def CreateKeyEx(self, _root, path, _reserved, _access):
        return self.Key(self.keys.setdefault(path, {}))

    def OpenKey(self, _root, path, *_):
        if path not in self.keys:
            raise FileNotFoundError(path)
        return self.Key(self.keys[path])

    CloseKey = staticmethod(lambda _: None)

    def QueryValueEx(self, key, name):
        if name not in key.values:
            raise FileNotFoundError(name)
        return key.values[name]

    def SetValueEx(self, key, name, _reserved, kind, value):
        key.values[name] = (value, kind)

    def DeleteValue(self, key, name):
        del key.values[name]


@pytest.fixture
def win(monkeypatch):
    kernel, registry = Kernel(), Registry()
    monkeypatch.setattr(ctypes, "WinDLL", lambda *_, **__: kernel, raising=False)
    monkeypatch.setattr(ctypes, "windll", types.SimpleNamespace(kernel32=kernel, user32=kernel), raising=False)
    monkeypatch.setattr(ctypes, "get_last_error", lambda: kernel.says.get("error", 0), raising=False)
    monkeypatch.setattr(ctypes, "WinError", lambda code: OSError(code, "WinError"), raising=False)
    monkeypatch.setitem(sys.modules, "winreg", registry)
    for module in (agent_process, agent_setup, app, client, command, restart, serve, service, settings, setup, update, usb, claude_code):
        monkeypatch.setattr(module, "WINDOWS", True)
    return types.SimpleNamespace(kernel=kernel, registry=registry)


def programs(monkeypatch, *modules, **says):
    """subprocess.run answers from `says`, by the name of the program. Returns what was started."""
    ran = []

    def run(cmd, **more):
        ran.append(cmd)
        out = says.get(Path(cmd[0]).stem, "")
        if isinstance(out, Exception):
            raise out
        return subprocess.CompletedProcess(cmd, out if isinstance(out, int) else 0, "" if isinstance(out, int) else out, "")
    for module in modules or (windows,):
        monkeypatch.setattr(module.subprocess, "run", run)
    return ran


# ------------------------------------------------------------------ programs

def test_a_job_ends_everything_and_says_when_it_cannot(win):
    job = windows.Job()
    assert win.kernel.names() == ["CreateJobObjectW", "SetInformationJobObject"]
    limits = win.kernel.calls[1][3]
    assert ctypes.c_uint32.from_buffer(limits, 16).value == 0x2000   # everything goes when this process is gone
    job.add(types.SimpleNamespace(_handle=7, poll=lambda: None))
    job.kill()
    job.close()
    job.close()
    assert win.kernel.names()[2:] == ["AssignProcessToJobObject", "TerminateJobObject", "CloseHandle"], "closed only once"
    win.kernel.says["AssignProcessToJobObject"] = 0
    job.add(types.SimpleNamespace(_handle=7, poll=lambda: 0))   # it has ended already, that is no error
    with pytest.raises(OSError):
        job.add(types.SimpleNamespace(_handle=7, poll=lambda: None))
    win.kernel.says["SetInformationJobObject"] = 0
    with pytest.raises(OSError):
        windows.Job()


def test_an_agent_runs_in_a_job(win, tmp_path, monkeypatch):
    done = []

    class Job:
        def add(self, proc):
            self.proc = proc

        def kill(self):
            done.append("kill")
            self.proc.kill()

        def close(self):
            done.append("close")
    monkeypatch.setattr(windows, "Job", Job)
    with pytest.raises(ZeroDivisionError):
        with agent_process.AgentProcess([sys.executable, "-c", "import time; print('{\"a\": 1}', flush=True); time.sleep(30)"], str(tmp_path), 20) as agent:
            assert next(iter(agent)) == {"a": 1}
            raise ZeroDivisionError
    assert done == ["kill", "close"]


def test_powershell(win, monkeypatch):
    ran = programs(monkeypatch, powershell="Grüße\r\n")
    assert windows.powershell("x") == "Grüße" and ran[0][:3] == ["powershell", "-NoProfile", "-NonInteractive"]
    programs(monkeypatch, powershell=subprocess.TimeoutExpired("powershell", 1))
    assert windows.powershell("x") == ""
    assert windows.quoted("it's") == "'it''s'"


def test_command_lines(win, monkeypatch):
    ran = programs(monkeypatch, tasklist="INFO: No tasks\n")
    assert windows.command_lines("claude.exe") == [] and len(ran) == 1, "the slow question is not asked"
    programs(monkeypatch, tasklist='"claude.exe","12"', powershell='"C:\\claude.exe" --resume abc\nclaude.exe\n')
    assert windows.command_lines("claude.exe") == [["C:\\claude.exe", "--resume", "abc"], ["claude.exe"]]
    assert list(claude_code._command_lines()) == [["C:\\claude.exe", "--resume", "abc"], ["claude.exe"]]


# ------------------------------------------------------------------ the computer

def test_what_the_computer_says(win):
    def memory(state):
        state[1] = 16 << 30
    win.kernel.says["GlobalMemoryStatusEx"] = memory
    assert windows.memory_gb() == setup.memory_gb() == 16

    def power(state):
        state[0] = 1
        return 1
    win.kernel.says["GetSystemPowerStatus"] = power
    assert windows.on_mains()
    win.kernel.says["GetSystemPowerStatus"] = 0
    assert not windows.on_mains()
    assert windows.colours()
    win.kernel.says["SetConsoleMode"] = 0
    assert not windows.colours()


def test_who_listens_and_the_firewall(win, monkeypatch):
    programs(monkeypatch, powershell="python (12)\nnode (13)\n")
    assert setup.who_listens(10041) == "python (12), node (13)"
    ran = programs(monkeypatch, powershell="10041")
    assert windows.firewall_open(10041) and not windows.firewall_open(80) and windows.open_firewall(10041)
    asks = next(c[-1] for c in ran if "RunAs" in c[-1])
    assert "-RemoteAddress LocalSubnet" in asks and "-LocalPort 10041" in asks, "never for the whole internet"


def test_certificates_of_the_company_are_added(win, monkeypatch, tmp_path):
    import ssl
    certifi = types.SimpleNamespace(contents=lambda: "THE USUAL ONES")
    monkeypatch.setitem(sys.modules, "certifi", certifi)
    monkeypatch.setattr(ssl, "enum_certificates", lambda store: [(b"own" + store.encode(), "x509_asn", True), (b"no", "pkcs_7_asn", True),
                                                                 (b"untrusted", "x509_asn", False)], raising=False)
    windows.write_certificates(tmp_path / "data/all.pem")
    text = (tmp_path / "data/all.pem").read_text()
    assert text.startswith("THE USUAL ONES\n") and text.count("BEGIN CERTIFICATE") == 2


def test_the_path_gets_the_folder_once(win):
    folder = Path("C:\\Users\\me\\bin")
    assert windows.add_to_path(folder)
    assert win.registry.keys["Environment"]["Path"] == (str(folder), 2)
    assert "SendMessageTimeoutW" in win.kernel.names(), "other windows hear of it"
    assert not windows.add_to_path(folder)
    win.registry.keys["Environment"]["Path"] = ("C:\\a;", 1)
    windows.add_to_path(folder)
    assert win.registry.keys["Environment"]["Path"] == (f"C:\\a;{folder}", 1), "what was there stays, also its kind"


# ------------------------------------------------------------------ autostart

@pytest.fixture
def key(win, tmp_path, monkeypatch):
    """The autostart of a Kiste in tmp_path. `started` are the programs it was started with."""
    started = []
    monkeypatch.setattr(windows.subprocess, "Popen", lambda cmd, **more: started.append((cmd, more)))
    win.kernel.says["OpenEventW"] = lambda *_: 1 if win.kernel.events else 0
    win.kernel.says["SetEvent"] = lambda *_: win.kernel.events.clear()   # `keep` hears the bell and goes home
    it = windows.RunKey(tmp_path)
    it.started = started
    return it


def test_autostart(key, win, monkeypatch, tmp_path):
    assert key.available() and key.installed() == [] and not key.running()
    key.uninstall()   # nothing there, nothing happens
    win.kernel.events.add("an old one")
    key.install({"server": ["python"], "pocket-tts": ["pocket"]}, {"PATH": "x"}, awake=True)
    assert key.installed() == ["pocket-tts", "server"] and not key.running(), "the old one was asked to end"
    plan = json.loads((tmp_path / "data/autostart.json").read_text())
    assert plan == {"commands": {"server": ["python"], "pocket-tts": ["pocket"]}, "env": {"PATH": "x"}, "awake": True}
    entry = win.registry.keys[windows.RUN][windows.NAME][0]
    assert "pythonw.exe" in entry and "autostart.pyw" in entry
    cmd, more = key.started[0]
    assert cmd == key._command() and more["creationflags"] & windows.OUT_OF_JOB
    assert "server.log" in key.log_command()[-1]
    other = windows.RunKey(tmp_path / "another")
    assert other.installed() == [], "that of another folder is not ours"
    other.uninstall()
    assert key.installed()
    key.uninstall()
    assert key.installed() == [] and not key.plan.exists() and windows.NAME not in win.registry.keys[windows.RUN]


def test_some_terminals_do_not_let_a_program_out(key, monkeypatch):
    tried = []

    def popen(_cmd, creationflags, **_):
        tried.append(creationflags)
        if len(tried) == 1 or key.stubborn:
            raise PermissionError
    key.stubborn = False
    monkeypatch.setattr(windows.subprocess, "Popen", popen)
    key.start()
    assert len(tried) == 2 and tried[1] == tried[0] & ~windows.OUT_OF_JOB
    key.stubborn = True
    with pytest.raises(PermissionError):
        key.start()


def test_one_that_does_not_stop_is_an_error(key, win, monkeypatch):
    win.kernel.events.add("deaf")
    win.kernel.says["SetEvent"] = 1
    clock = iter(range(0, 1000, 15))
    monkeypatch.setattr(windows.time, "monotonic", lambda: next(clock))
    monkeypatch.setattr(windows.time, "sleep", lambda _: None)
    with pytest.raises(RuntimeError, match="does not stop"):
        key.stop()


class Program:
    def __init__(self, code):
        self.returncode, self._handle, self.waited = code, 1, False

    def poll(self):
        return self.returncode

    def wait(self):
        self.waited = True


def test_keep_runs_the_programs_until_it_rings(win, tmp_path, monkeypatch):
    """`server` wants to be started again, `voice` does not start at all, `gone` does not exist."""
    (tmp_path / "data/logs").mkdir(parents=True)
    (tmp_path / "data/autostart.json").write_text(json.dumps({"commands": {"server": ["s"], "voice": ["v"], "gone": ["g"]}, "env": {"PATH": "mine"}, "awake": True}))
    big = tmp_path / "data/logs/server.log"
    big.write_bytes(b"x" * 5_000_001)
    started, envs = [], []

    def popen(cmd, env, **_):
        if cmd == ["g"]:
            raise OSError("there is no g")
        started.append(cmd[0])
        envs.append(env)
        return Program({"s": windows.RESTART, "v": 1}[cmd[0]] if len(started) < 5 else None)
    rounds = iter([False, False, False, True])
    monkeypatch.setattr(windows._Bell, "wait", lambda *_: next(rounds))
    monkeypatch.setattr(windows.subprocess, "Popen", popen)
    monkeypatch.setattr(windows, "on_mains", lambda: True)
    windows.keep(tmp_path)
    assert started.count("v") == 1, "one that breaks at once has to wait"
    assert started.count("s") == 4, "a restart that was asked for does not"
    assert envs[0]["PATH"].startswith("mine" + os.pathsep) and envs[0][windows.KEPT] == "1"
    assert (tmp_path / "data/logs/server.old.log").stat().st_size == 5_000_001 and big.stat().st_size == 0
    assert b"there is no g" in (tmp_path / "data/logs/gone.log").read_bytes()
    assert ("SetThreadExecutionState", 0x80000001) in win.kernel.calls and "TerminateJobObject" in win.kernel.names()


def test_only_one_keeps_at_a_time(win, tmp_path, monkeypatch):
    monkeypatch.setattr(windows.subprocess, "Popen", lambda *_, **__: pytest.fail("nothing may start"))
    windows.keep(tmp_path)   # no plan: uninstalled in the meantime
    win.kernel.says["error"] = 183
    (tmp_path / "data").mkdir()
    (tmp_path / "data/autostart.json").write_text("{}")
    windows.keep(tmp_path)
    assert windows._Bell(tmp_path)._name == windows._Bell(tmp_path)._name != windows._Bell(tmp_path / "x")._name


def test_the_bell(win):
    bell = windows._Bell(Path("x"))
    assert bell.hang_up()
    win.kernel.says["WaitForSingleObject"] = 0
    assert bell.wait(1) and win.kernel.calls[-1][2] == 1000
    win.kernel.says["WaitForSingleObject"] = 258
    assert not bell.wait(1)
    win.kernel.says["OpenEventW"] = 0
    assert not bell.there()


def test_started_at_login(win, monkeypatch):
    kept = []
    monkeypatch.setattr(windows, "keep", lambda: kept.append(os.getcwd()))
    monkeypatch.chdir("/")
    monkeypatch.setattr(sys, "path", ["x", *sys.path])
    runpy.run_path(str(settings.ROOT / "install/autostart.pyw"))
    assert kept == [str(settings.ROOT)]


# ------------------------------------------------------------------ everything that asks `if WINDOWS`

def test_the_command_kiste(win, tmp_path, monkeypatch):
    monkeypatch.setenv("HOME", str(tmp_path))
    monkeypatch.setattr(setup, "ROOT", tmp_path / "100% mine")
    real_write, real_read = Path.write_text, Path.read_text
    monkeypatch.setattr(Path, "write_text", lambda self, text, encoding=None, **k: real_write(self, text, "utf-8", **k))   # there is no "oem" here
    monkeypatch.setattr(Path, "read_text", lambda self, encoding=None, errors=None: real_read(self, "utf-8", errors))
    assert setup.put_command() == "kiste"
    file = tmp_path / ".local/bin/kiste.cmd"
    assert "100%% mine" in file.read_text() and file.read_bytes().count(b"\r\n") == 4
    assert str(file.parent) in win.registry.keys["Environment"]["Path"][0]
    monkeypatch.setattr(service, "ROOT", tmp_path / "100%% mine")   # as it stands in the file
    key = types.SimpleNamespace(uninstall=lambda: None)
    monkeypatch.setattr(service, "autostart", lambda: key)
    assert service.uninstall([]) == 0 and not file.exists()
    file.write_text("something else")
    assert setup.put_command().startswith("cd ") and file.read_text() == "something else"


def test_main_starts_itself_with_utf8(win, monkeypatch):
    monkeypatch.setattr(sys, "argv", ["kiste", "version"])
    ran = programs(monkeypatch, command, **{Path(sys.executable).stem: 3})
    assert command.main() == 3 and ran[0][1:] == ["-X", "utf8", "-m", "kiste", "version"]
    monkeypatch.setattr(sys, "flags", types.SimpleNamespace(utf8_mode=1))
    monkeypatch.setenv("PATH", "x")
    monkeypatch.setattr(command.importlib, "import_module", lambda *_: types.SimpleNamespace(main=lambda _: 0))
    assert command.main() == 0 and str(command.GIT) in os.environ["PATH"]


def test_files_in_use(monkeypatch, tmp_path):
    """Another program reads the file for a moment, then it is free; one that stays busy is an error."""
    real, tries = _runtime._replace, []

    def busy(self, target):
        tries.append(target)
        if len(tries) < 3:
            raise PermissionError
        return real(self, target)
    monkeypatch.setattr(_runtime, "_replace", busy)
    (tmp_path / "a").write_text("1")
    _runtime._replace_patiently(tmp_path / "a", tmp_path / "b")
    assert (tmp_path / "b").read_text() == "1" and len(tries) == 3
    with _runtime._open_patiently(tmp_path / "b") as f:
        assert f.read() == "1"
    clock = iter((0, 1, 2, 4))
    monkeypatch.setattr(_runtime.time, "monotonic", lambda: next(clock))
    monkeypatch.setattr(_runtime.time, "sleep", lambda _: None)

    def always():
        raise PermissionError
    with pytest.raises(PermissionError):
        _runtime._patient(always, lambda: True)
    clock = iter((0, 1))
    with pytest.raises(PermissionError):
        _runtime._patient(always, lambda: False)   # a folder: waiting does not help


def test_restart_is_left_to_whoever_started_it(win, w, monkeypatch):
    restart.flag(w.server.settings).touch()
    monkeypatch.setattr(restart.time, "sleep", lambda _: None)
    monkeypatch.setattr(w.server.pipeline, "idle_s", lambda: 99)
    monkeypatch.setattr(restart.logging, "shutdown", lambda: None)

    class Gone(Exception):
        pass

    def leave(code):
        raise Gone(code)
    monkeypatch.setattr(restart.os, "_exit", leave)
    with pytest.raises(Gone) as gone:
        restart.watch(w.server)
    assert gone.value.args == (windows.RESTART,) and not restart.flag(w.server.settings).exists()


def test_serve_starts_the_server_again(win, monkeypatch, tmp_path):
    codes = [windows.RESTART, windows.RESTART, 5]
    monkeypatch.setattr(serve.subprocess, "run", lambda *_, **__: types.SimpleNamespace(returncode=codes.pop(0)))
    monkeypatch.setenv("KISTE_TTS", "piper")
    assert serve.main([]) == 5 and not codes


def test_update_from_inside_of_the_server(win, monkeypatch, tmp_path, capsys):
    (tmp_path / ".git").mkdir()
    monkeypatch.setattr(update, "ROOT", tmp_path)
    monkeypatch.setenv("KISTE_KEPT", "1")
    assert update.main([]) == 1 and "in a window" in capsys.readouterr().out


def test_names_of_windows(win, monkeypatch, tmp_path):
    zones = types.SimpleNamespace(__file__=str(tmp_path / "tzdata/__init__.py"))
    monkeypatch.setitem(sys.modules, "tzdata", zones)
    monkeypatch.setitem(sys.modules, "tzlocal", types.SimpleNamespace(get_localzone_name=lambda: "Europe/Berlin"))
    monkeypatch.delenv("TZ", raising=False)
    assert settings._zones() == (tmp_path / "tzdata/zoneinfo", "Europe/Berlin")
    assert isinstance(service.autostart(), windows.RunKey)
    monkeypatch.setenv("PATH", "C;D" if os.pathsep == ";" else "C:D")
    env = service.environment(Settings({}, tmp_path))
    assert env["PATH"].split(os.pathsep)[-2:] == ["C", "D"]
    folder, _ = agent_setup.about_folder(f'"{tmp_path}"')   # copied as a path
    assert folder == str(tmp_path)


def test_go_on_in_the_terminal(win, tmp_path, monkeypatch):
    monkeypatch.setattr(agent_setup.subprocess, "run", lambda cmd, **_: types.SimpleNamespace(returncode=len(cmd)))
    monkeypatch.chdir(tmp_path)
    s = Settings({"KISTE_BRAIN": "claude-code", "KISTE_CLAUDE_CODE_FOLDER": str(tmp_path), "KISTE_CLAUDE_CODE_PROGRAM": "claude"}, tmp_path)
    with pytest.raises(SystemExit) as end:
        agent_setup.go_on(s, "abc", ["--more"])
    assert end.value.code == len(["claude", "--resume", "abc", "--more"])


def test_the_app(win, monkeypatch, tmp_path):
    monkeypatch.setenv("APPDATA", str(tmp_path))
    assert app.notes() == tmp_path / app.ID and not app.installed()
    win.registry.keys[r"Software\Microsoft\Windows\CurrentVersion\Uninstall\Kiste"] = {}
    assert app.installed()
    monkeypatch.setattr(app.subprocess, "run", lambda *_, **__: types.SimpleNamespace(stdout=b"kiste-desktop.exe 12"))
    assert app.is_open()


def test_an_answer_is_played(win, monkeypatch, tmp_path):
    played = []
    sound = types.SimpleNamespace(SND_FILENAME=1, PlaySound=lambda file, _: played.append(Path(file).read_bytes()[:4]))
    monkeypatch.setitem(sys.modules, "winsound", sound)
    from conftest import beep
    from kiste import audio
    (tmp_path / "a.wav").write_bytes(beep())
    audio.wav_to_m4a([tmp_path / "a.wav"], tmp_path / "a.m4a")
    c = client.Client(Settings({}, tmp_path))
    monkeypatch.setattr(c, "get", lambda *_: (tmp_path / "a.m4a").read_bytes())
    c.play({"id": "x", "status": "done"})
    assert played == [b"RIFF"]

    def silent(*_):
        raise RuntimeError("no loudspeaker")
    sound.PlaySound = silent
    c.play({"id": "x", "status": "done"})


def test_the_keys_of_its_window(monkeypatch):
    keys = iter("\xe0H\x00P\xe0Kx\x03\x1a")
    monkeypatch.setattr(terminal, "msvcrt", types.SimpleNamespace(getwch=lambda: next(keys)), raising=False)
    monkeypatch.setattr(terminal.os, "name", "nt")
    try:
        got = [terminal._key(0) for _ in range(4)]
        for error in (KeyboardInterrupt, EOFError):
            with pytest.raises(error):
                terminal._key(0)
        with terminal._each_key(0):
            pass
        monkeypatch.setattr("builtins.input", lambda _: "typed")
        line = terminal._line(True)
        monkeypatch.setattr(ctypes, "windll", types.SimpleNamespace(kernel32=types.SimpleNamespace(GetUserDefaultUILanguage=lambda: 0x407)), raising=False)
        language = terminal.system_language()
    finally:
        monkeypatch.undo()   # pathlib looks at os.name as well
    assert (got, line, language) == (["\x1b[A", "\x1b[B", "", "x"], "typed", "de")


def test_the_box_on_a_serial_port(win, monkeypatch):
    class Serial:
        def __init__(self, *_, **__):
            self.dtr = self.rts = self.port = None
            self.buffer, self.is_open = b"", False

        def open(self):
            assert self.dtr is False and self.rts is False, "opening must not restart the box"
            self.is_open = True

        def write(self, data):
            assert self.is_open and b"KISTE" in data
            self.buffer = b'log\nKISTE {"nets": []}\n'

        in_waiting = property(lambda self: len(self.buffer))

        def read(self, n):
            out, self.buffer = self.buffer[:n], self.buffer[n:]
            return out

        def close(self):
            self.is_open = False
    monkeypatch.setitem(sys.modules, "serial", types.SimpleNamespace(Serial=Serial))
    ports = [types.SimpleNamespace(device="COM7", vid=usb.ESPRESSIF), types.SimpleNamespace(device="COM3", vid=1)]
    for name in ("serial.tools", "serial.tools.list_ports"):
        monkeypatch.setitem(sys.modules, name, types.SimpleNamespace(comports=lambda: ports))
    assert usb.ports() == ["COM7"] and usb.find_port() == "COM7"
    box = usb.Box("COM7")
    assert box.ask({"op": "state"}) == {"nets": []}
    assert box.line.read(0) == b""
    box.close()


def test_setup_asks_for_the_firewall(win, monkeypatch, capsys):
    monkeypatch.setattr(windows, "firewall_open", lambda _: False)
    monkeypatch.setattr(windows, "open_firewall", lambda _: False)
    monkeypatch.setattr("builtins.input", lambda _: "y")
    setup.reachable(Ask(False), 10041)
    assert "kiste connect" in capsys.readouterr().out
    monkeypatch.setattr(windows, "open_firewall", lambda _: pytest.fail("nobody was asked"))
    setup.reachable(Ask(True), 10041)


def test_claude_comes_with_the_installer_for_windows(win):
    assert claude_code.SETUP._script == claude_code.SETUP.installer_windows != ""
