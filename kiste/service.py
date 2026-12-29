"""kiste logs: shows what the server is doing right now, Ctrl+C ends it.
kiste uninstall: stops the server and takes it out of the autostart. Everything else stays where it is.

The autostart needs no sudo and is only for the logged-in user: launchd on a Mac, systemd on Linux, for Windows see windows.py.
"""
from __future__ import annotations

import os
import plistlib
import subprocess
import sys
import time
from pathlib import Path
from urllib.parse import urlparse

from . import registry
from .settings import PYTHON, ROOT, WINDOWS, Settings

POCKET_MODELS = {"de": "german_24l", "en": "english"}   # `german` is smaller, but repeats words

UNIX = ("/opt/homebrew/bin", "/usr/local/bin", "/usr/bin", "/bin", "/usr/sbin", "/sbin")


def quiet(*cmd: str) -> bool:
    try:
        return subprocess.run(cmd, capture_output=True).returncode == 0
    except FileNotFoundError:
        return False


def certificates() -> dict[str, str]:
    file = ROOT / "data/certificates.pem"   # install.sh writes it on a Mac, setup.py on Windows
    return {"SSL_CERT_FILE": str(file), "REQUESTS_CA_BUNDLE": str(file)} if file.exists() else {}


def programs(settings: Settings) -> dict[str, list[str]]:
    """What has to run, by the name of the service."""
    out = {}
    if settings.str("tts", "piper") == "pocket":
        port = urlparse(settings.str("pocket.url", "http://127.0.0.1:10042")).port
        out["pocket-tts"] = [str(ROOT / ("bin/pocket-tts.exe" if WINDOWS else "bin/pocket-tts")), "serve", "--host", "127.0.0.1", "--port", str(port), "--language",
                             POCKET_MODELS.get(settings.str("language", "en"), "english"), "--quantize"]
    return {**out, "server": [str(ROOT / PYTHON), "-m", "kiste", "serve", "--alone"]}


def environment(settings: Settings) -> dict[str, str]:
    chosen = [settings.str(f"{brain.replace('-', '_')}.program") for brain in registry.available("brain", settings)]
    agents = [str(Path(p).expanduser().parent) for p in chosen if os.path.dirname(p)]
    path = [*agents, str(Path.home() / ".local/bin"), *(os.environ["PATH"].split(os.pathsep) if WINDOWS else UNIX)]
    # Pocket TTS with a thread on every core was about twice as slow on a processor with four
    env = {"PATH": os.pathsep.join(dict.fromkeys(path)), "RAYON_NUM_THREADS": str(max(2, min(4, (os.cpu_count() or 4) // 2)))}
    return env | certificates()


class Launchd:
    def __init__(self) -> None:
        self.folder = Path.home() / "Library/LaunchAgents"
        self.logs = Path.home() / "Library/Logs/Kiste"
        self.domain = f"gui/{os.getuid()}"

    def available(self) -> bool:
        return True

    def installed(self) -> list[str]:
        return [f.stem.removeprefix("kiste.") for f in sorted(self.folder.glob("kiste.*.plist"))]

    def _stop(self, name: str) -> None:   # bootout returns before the service is gone, and bootstrap fails until then
        quiet("launchctl", "bootout", f"{self.domain}/kiste.{name}")
        for _ in range(20):
            if not quiet("launchctl", "print", f"{self.domain}/kiste.{name}"):
                return
            time.sleep(1)
        raise RuntimeError(f"kiste.{name} does not stop")

    def install(self, commands: dict[str, list[str]], env: dict[str, str], awake: bool = False) -> None:
        for folder in (self.folder, self.logs):
            folder.mkdir(parents=True, exist_ok=True)
        for name, cmd in commands.items():
            log = str(self.logs / f"kiste.{name}.log")
            file = self.folder / f"kiste.{name}.plist"
            file.write_bytes(plistlib.dumps({
                "Label": f"kiste.{name}",
                "ProgramArguments": [*(["/usr/bin/caffeinate", "-s"] if awake and name == "server" else []), *cmd],
                "WorkingDirectory": str(ROOT), "EnvironmentVariables": env, "RunAtLoad": True, "KeepAlive": True,
                "ThrottleInterval": 10, "ProcessType": "Interactive",   # otherwise macOS slows it down as background work
                "StandardOutPath": log, "StandardErrorPath": log}))
            self._stop(name)
            subprocess.run(["launchctl", "bootstrap", self.domain, str(file)], check=True)

    def uninstall(self) -> None:
        for name in self.installed():
            self._stop(name)
            (self.folder / f"kiste.{name}.plist").unlink()

    def running(self) -> bool:
        return quiet("launchctl", "print", f"{self.domain}/kiste.server")

    def log_command(self) -> list[str]:
        return ["tail", "-n", "50", "-F", *(str(self.logs / f"kiste.{n}.log") for n in self.installed())]


class Systemd:
    def __init__(self) -> None:
        self.folder = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config") / "systemd/user"

    def available(self) -> bool:
        return quiet("systemctl", "--user", "show-environment")

    def installed(self) -> list[str]:
        return [f.stem.removeprefix("kiste-") for f in sorted(self.folder.glob("kiste-*.service"))]

    @staticmethod
    def quoted(text: str) -> str:
        return '"' + text.replace("\\", "\\\\").replace('"', '\\"').replace("%", "%%") + '"'

    def install(self, commands: dict[str, list[str]], env: dict[str, str], awake: bool = False) -> None:
        self.folder.mkdir(parents=True, exist_ok=True)
        for name, cmd in commands.items():
            (self.folder / f"kiste-{name}.service").write_text("\n".join([
                "[Unit]", f"Description=Kiste: {name}", "After=network-online.target", "",
                "[Service]", f"WorkingDirectory={str(ROOT).replace('%', '%%')}",
                *(f"Environment={self.quoted(f'{k}={v}')}" for k, v in env.items()),
                f"ExecStart={' '.join(map(self.quoted, cmd)).replace('$', '$$')}", "Restart=always", "RestartSec=5",
                "# the box always has a call open, it would hold up the stop for 90 s", "TimeoutStopSec=15", "",
                "[Install]", "WantedBy=default.target", ""]))
        units = [f"kiste-{name}.service" for name in commands]
        for cmd in (["daemon-reload"], ["enable", "-q", *units], ["restart", *units]):
            subprocess.run(["systemctl", "--user", *cmd], check=True)
        if not quiet("loginctl", "enable-linger"):
            print("It only runs while you are logged in. To change that:  sudo loginctl enable-linger $USER")

    def uninstall(self) -> None:
        units = [f"kiste-{name}.service" for name in self.installed()]
        if units:
            quiet("systemctl", "--user", "disable", "--now", *units)
            for unit in units:
                (self.folder / unit).unlink()
            quiet("systemctl", "--user", "daemon-reload")

    def running(self) -> bool:
        return quiet("systemctl", "--user", "is-active", "kiste-server.service")

    def log_command(self) -> list[str]:
        return ["journalctl", "--user", "-n", "50", "-f", *(x for n in self.installed() for x in ("-u", f"kiste-{n}.service"))]


def autostart():
    if WINDOWS:
        from .windows import RunKey
        return RunKey()
    return Launchd() if sys.platform == "darwin" else Systemd()


def logs(_args: list[str]) -> int:
    service = autostart()
    if not service.installed():
        print("The Kiste is not in the autostart, so its log is in the window where it runs.")
        return 1
    return subprocess.run(service.log_command()).returncode


def uninstall(_args: list[str]) -> int:
    autostart().uninstall()
    command = Path.home() / ".local/bin" / ("kiste.cmd" if WINDOWS else "kiste")
    if command.exists() and str(ROOT) in command.read_text(encoding="oem" if WINDOWS else "utf-8", errors="ignore"):
        command.unlink()
    print(f"Stopped and out of the autostart. Settings, conversations and models are still in {ROOT}")
    return 0
