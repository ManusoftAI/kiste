"""What only Windows does differently. Nobody imports this on another system, except for its tests.

The autostart needs no administrator: an entry under Run in the registry starts `keep` when the user logs in, and that keeps the
programs running, without a window. Not the task scheduler: it wants an administrator for this, stops on battery and after three days.
"""
from __future__ import annotations

import ctypes
import hashlib
import json
import os
import subprocess
import sys
import time
from pathlib import Path

from .settings import ROOT

RESTART = 75          # the server ends with it when it wants to be started again: Windows cannot replace a running program
KEPT = "KISTE_KEPT"   # set for everything that `keep` has started, also for the agents of the server
RUN, NAME = r"Software\Microsoft\Windows\CurrentVersion\Run", "Kiste Server"
RULE = "Kiste Server"
NO_WINDOW, DETACHED, OWN_GROUP, OUT_OF_JOB = 0x08000000, 0x8, 0x200, 0x01000000


def _kernel():
    k = ctypes.WinDLL("kernel32", use_last_error=True)
    for name in ("CreateJobObjectW", "CreateEventW", "OpenEventW", "GetStdHandle"):
        getattr(k, name).restype = ctypes.c_void_p
    return k


# ------------------------------------------------------------------ programs

class Job:
    """Everything that a program starts, and what that starts. It ends with kill(), and also when this process is gone."""

    def __init__(self) -> None:
        self._k = _kernel()
        self._job = ctypes.c_void_p(self._k.CreateJobObjectW(None, None))
        limits = (ctypes.c_byte * 144)()                                # JOBOBJECT_EXTENDED_LIMIT_INFORMATION of 64 bit
        ctypes.c_uint32.from_buffer(limits, 16).value = 0x2000          # LimitFlags = KILL_ON_JOB_CLOSE
        if not self._job or not self._k.SetInformationJobObject(self._job, 9, limits, len(limits)):
            raise ctypes.WinError(ctypes.get_last_error())

    def add(self, proc: subprocess.Popen) -> None:
        if not self._k.AssignProcessToJobObject(self._job, ctypes.c_void_p(int(proc._handle))) and proc.poll() is None:
            raise ctypes.WinError(ctypes.get_last_error())

    def kill(self) -> None:
        self._k.TerminateJobObject(self._job, 1)

    def close(self) -> None:
        if self._job:
            self._k.CloseHandle(self._job)
            self._job = None


def powershell(command: str, timeout: float = 30) -> str:
    try:
        return subprocess.run(["powershell", "-NoProfile", "-NonInteractive", "-Command", "[Console]::OutputEncoding=[Text.Encoding]::UTF8;" + command],
                              capture_output=True, text=True, encoding="utf-8", errors="replace", timeout=timeout,
                              stdin=subprocess.DEVNULL, creationflags=NO_WINDOW).stdout.strip()
    except (OSError, subprocess.TimeoutExpired):
        return ""


def quoted(text: str) -> str:
    """For PowerShell."""
    return "'" + str(text).replace("'", "''") + "'"


def command_lines(program: str) -> list[list[str]]:
    """The arguments of every running program with this name. Asking for them takes a second, so first whether there is one at all."""
    found = subprocess.run(["tasklist", "/FI", f"IMAGENAME eq {program}", "/FO", "CSV", "/NH"], capture_output=True, text=True, errors="replace",
                           timeout=10, creationflags=NO_WINDOW).stdout
    if program.lower() not in found.lower():
        return []
    lines = powershell(f"Get-CimInstance Win32_Process -Filter {quoted(f'Name={chr(34)}{program}{chr(34)}')} | % CommandLine")
    return [line.replace('"', "").split() for line in lines.splitlines()]


# ------------------------------------------------------------------ the computer

def memory_gb() -> float:
    state = (ctypes.c_uint64 * 8)()   # MEMORYSTATUSEX: two numbers of 32 bits, then the size in bytes
    ctypes.c_uint32.from_buffer(state).value = 64
    _kernel().GlobalMemoryStatusEx(state)
    return state[1] / (1 << 30)


def on_mains() -> bool:
    power = (ctypes.c_byte * 12)()
    return bool(_kernel().GetSystemPowerStatus(power)) and power[0] == 1


def colours() -> bool:
    """Whether this window can do them. The old one has to be told to."""
    k, mode = _kernel(), ctypes.c_uint32()
    out = ctypes.c_void_p(k.GetStdHandle(ctypes.c_uint32(-11 & 0xFFFFFFFF)))
    return bool(k.GetConsoleMode(out, ctypes.byref(mode)) and k.SetConsoleMode(out, mode.value | 0x4))


def who_listens(port: int) -> str:
    out = powershell(f"Get-NetTCPConnection -State Listen -LocalPort {port} -ErrorAction SilentlyContinue | select -Unique -Expand OwningProcess |"
                     " % { $p = Get-Process -Id $_; $p.ProcessName + ' (' + $p.Id + ')' }")
    return ", ".join(out.splitlines())


def write_certificates(file: Path) -> None:
    """Company proxies sign everything with their own certificate. Windows trusts it, Python's packages only know their own list, and Windows
    gets the usual ones only when it needs them for the first time: so both together."""
    import ssl
    import certifi
    own = [ssl.DER_cert_to_PEM_cert(data) for store in ("ROOT", "CA") for data, kind, trust in ssl.enum_certificates(store)
           if kind == "x509_asn" and trust is True]
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_text(certifi.contents() + "\n" + "".join(own), encoding="ascii", errors="ignore")


def firewall_open(port: int) -> bool:
    return powershell(f"(Get-NetFirewallRule -DisplayName {quoted(RULE)} -ErrorAction SilentlyContinue | ? Enabled -eq True | "
                      f"Get-NetFirewallPortFilter).LocalPort") == str(port)


def open_firewall(port: int) -> bool:
    """Only for the own network, but also if Windows takes that for a public one, as it does with every new Wi-Fi. This is the only thing
    that needs an administrator: Windows asks."""
    rule = (f"Get-NetFirewallRule -DisplayName {quoted(RULE)} -ErrorAction SilentlyContinue | Remove-NetFirewallRule; "
            f"New-NetFirewallRule -DisplayName {quoted(RULE)} -Direction Inbound -Action Allow -Protocol TCP -LocalPort {port} -RemoteAddress LocalSubnet")
    powershell(f"Start-Process powershell -Verb RunAs -Wait -WindowStyle Hidden -ArgumentList '-NoProfile','-Command',{quoted(chr(34) + rule + chr(34))}", 180)
    return firewall_open(port)


def add_to_path(folder: Path) -> bool:
    """For new windows. True = it was not there yet."""
    import winreg
    with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER, "Environment", 0, winreg.KEY_READ | winreg.KEY_WRITE) as key:
        try:
            now, kind = winreg.QueryValueEx(key, "Path")
        except FileNotFoundError:
            now, kind = "", winreg.REG_EXPAND_SZ
        if str(folder).lower() in [os.path.expandvars(x).rstrip("\\").lower() for x in now.split(";")]:
            return False
        winreg.SetValueEx(key, "Path", 0, kind, ";".join(x for x in (now.strip(";"), str(folder)) if x))
    ctypes.windll.user32.SendMessageTimeoutW(0xFFFF, 0x1A, 0, "Environment", 2, 2000, None)   # tells everybody, otherwise it counts from the next login
    return True


# ------------------------------------------------------------------ autostart

class _Bell:
    """`keep` waits for it, so it can be ended from another window. As long as it exists, `keep` runs."""

    def __init__(self, root: Path) -> None:
        self._k = _kernel()
        self._name = "Global\\Kiste-" + hashlib.sha256(os.path.normcase(root).encode()).hexdigest()[:24]
        self._event = None

    def hang_up(self) -> bool:
        """False = there is one already."""
        self._event = ctypes.c_void_p(self._k.CreateEventW(None, True, False, self._name))
        return bool(self._event) and ctypes.get_last_error() != 183

    def wait(self, seconds: float) -> bool:
        return self._k.WaitForSingleObject(self._event, int(seconds * 1000)) == 0

    def there(self, ring: bool = False) -> bool:
        event = self._k.OpenEventW(0x100002, False, self._name)
        if not event:
            return False
        if ring:
            self._k.SetEvent(ctypes.c_void_p(event))
        self._k.CloseHandle(ctypes.c_void_p(event))
        return True


class RunKey:
    """See service.py, which has the ones for the other systems."""

    def __init__(self, root: Path = ROOT) -> None:
        self.root, self.plan, self.logs = root, root / "data/autostart.json", root / "data/logs"
        self.bell = _Bell(root)

    def available(self) -> bool:
        return True

    def installed(self) -> list[str]:
        import winreg
        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN) as key:
                command = winreg.QueryValueEx(key, NAME)[0]
            return sorted(json.loads(self.plan.read_text(encoding="utf-8"))["commands"]) if str(self.root) in command else []
        except (OSError, ValueError, KeyError):
            return []

    def install(self, commands: dict[str, list[str]], env: dict[str, str], awake: bool = False) -> None:
        import winreg
        self.stop()
        self.logs.mkdir(parents=True, exist_ok=True)
        self.plan.write_text(json.dumps({"commands": commands, "env": env, "awake": awake}, indent=1), encoding="utf-8")
        with winreg.CreateKeyEx(winreg.HKEY_CURRENT_USER, RUN, 0, winreg.KEY_WRITE) as key:
            winreg.SetValueEx(key, NAME, 0, winreg.REG_SZ, subprocess.list2cmdline(self._command()))   # at most 260 characters
        self.start()

    def _command(self) -> list[str]:
        return [str(self.root / ".venv/Scripts/pythonw.exe").replace("/", "\\"), "-X", "utf8", str(self.root / "install" / "autostart.pyw")]

    def start(self) -> None:
        for more in (OUT_OF_JOB, 0):   # some terminals end everything that was started in them
            try:
                subprocess.Popen(self._command(), cwd=self.root, creationflags=DETACHED | OWN_GROUP | more,
                                 stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                return
            except PermissionError:
                if not more:
                    raise

    def stop(self) -> None:
        end = time.monotonic() + 20
        while self.bell.there(ring=True):   # again and again: one that was only just started may take the place of the one that ends
            if time.monotonic() > end:
                raise RuntimeError("the Kiste server does not stop. Log out and in again")
            time.sleep(0.2)

    def uninstall(self) -> None:
        import winreg
        if not self.installed():   # perhaps that of another folder
            return
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, RUN, 0, winreg.KEY_WRITE) as key:
            winreg.DeleteValue(key, NAME)
        self.stop()
        self.plan.unlink(missing_ok=True)   # one that is only just starting goes home then

    def running(self) -> bool:
        return self.bell.there()

    def log_command(self) -> list[str]:
        return ["powershell", "-NoProfile", "-Command", "[Console]::OutputEncoding=[Text.Encoding]::UTF8; "
                f"Get-Content -LiteralPath {quoted(self.logs / 'server.log')} -Encoding UTF8 -Tail 50 -Wait"]


def _log(file: Path):
    if file.exists() and file.stat().st_size > 5_000_000:
        file.replace(file.with_suffix(".old.log"))
    return open(file, "ab")


def keep(root: Path = ROOT, pause: float = 10) -> None:
    """Runs what service.py has written down, again and again, until somebody rings. Started by install/autostart.pyw."""
    service = RunKey(root)
    if not service.bell.hang_up() or not service.plan.exists():
        return
    plan = json.loads(service.plan.read_text(encoding="utf-8"))
    env = {**os.environ, **plan["env"], KEPT: "1", "PYTHONUTF8": "1"}
    env["PATH"] = os.pathsep.join(dict.fromkeys((plan["env"].get("PATH", "") + os.pathsep + os.environ["PATH"]).split(os.pathsep)))
    job, running, begun = Job(), {}, {}
    try:
        while True:
            for name, cmd in plan["commands"].items():
                before = running.get(name)
                if before and before.poll() is None:
                    continue
                if before and before.returncode != RESTART and time.monotonic() - begun[name] < pause:   # it does not start: not too often
                    continue
                begun[name] = time.monotonic()
                with _log(service.logs / f"{name}.log") as log:
                    try:   # a console that nobody sees. The programs of the server share it, otherwise each one would open a window
                        running[name] = subprocess.Popen(cmd, cwd=root, env=env, stdin=subprocess.DEVNULL, stdout=log, stderr=log, creationflags=NO_WINDOW)
                        job.add(running[name])
                    except OSError as e:
                        log.write(f"{e}\n".encode())
            if plan.get("awake"):   # only the computer, the display may go dark
                ctypes.windll.kernel32.SetThreadExecutionState(0x80000001 if on_mains() else 0x80000000)
            if service.bell.wait(1):
                return
    finally:
        job.kill()
        for p in running.values():
            p.wait()
