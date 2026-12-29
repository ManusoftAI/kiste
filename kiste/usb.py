"""kiste box: puts the firmware on a box that is connected with a USB cable, and gives it Wi-Fi, server and language, so that nothing has
to be typed on the phone.

    kiste box --settings    leave the firmware as it is. Open Settings, Setup on the box first
    kiste box --firmware    only the firmware, no settings
    kiste box --erase       like new: keeps a copy of what is stored on the box, erases everything, then sets it up
    kiste box --restore     puts that copy back
    kiste box --server http://ADDRESS:10041    for a server on another computer, also together with --erase or --settings

Without --erase, what is stored on the box stays. It answers over USB only while it shows its setup. After new firmware it opens that by itself.
"""
from __future__ import annotations

import argparse
import glob
import hashlib
import json
import os
import select
import shutil
import socket
import subprocess
import sys
import tarfile
import tempfile
import time
import urllib.error
import urllib.request
from datetime import datetime
from pathlib import Path
from typing import NamedTuple
from urllib.parse import urlsplit

from . import registry
from .agent_setup import program
from .client import Client, _direct
from .settings import ROOT, WINDOWS, Settings
from .setup import address
from .terminal import Ask, Stop, busy, say, show, speak, system_language, talking, wrong

RELEASE = "https://github.com/ManusoftAI/kiste/releases/latest/download/kiste-firmware.tar.gz"
ESPRESSIF = 0x303A   # makes the chip in the box
SETUP_MARK = b"KISTE SETUP\n"   # box_setup.c looks for it at the start and opens the setup
MARK_AT = "0x110000"             # partition "model", which nobody uses
STORED = (0x9000, 0x104000)      # start and size of the partitions "nvsfactory" and "nvs": all settings
PLACES = {"en": {"home": "Home", "work": "Work", "cloud": "Cloud"}, "de": {"home": "Zuhause", "work": "Firma", "cloud": "Cloud"}}   # names on the box
RESTORE_HINT = "What was stored on it before comes back with: kiste box --restore"
ERRORS = {"pwd": "The password needs 8 to 64 characters", "ssid": "The name is missing or too long", "full": "The box knows too many networks already",
          "save": "The box could not save it"}


# ------------------------------------------------------------------ firmware

def newest(dist: Path) -> bool:
    """Load the published firmware into `dist`, where boxes find their updates. If that does not work, the one that is there stays, or
    the one that came with the package is taken. False = there is none. One you have built yourself stays."""
    manifest = dist / "manifest.json"
    if manifest.exists() and not json.loads(manifest.read_text()).get("release"):
        return True
    dist.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=dist) as d:
        packed, sums = Path(d, "firmware.tar.gz"), Path(d, "sum")
        if any(subprocess.run(["curl", "-fsSL", "--retry", "2", url, "-o", str(file)], stderr=subprocess.DEVNULL).returncode
               for url, file in ((RELEASE + ".sha256", sums), (RELEASE, packed))):
            if manifest.exists():
                return True
            packed = dist / "kiste-firmware.tar.gz"
            sums = dist / "kiste-firmware.tar.gz.sha256"
            if not packed.exists() or not sums.exists():
                return False
        if hashlib.sha256(packed.read_bytes()).hexdigest() != sums.read_text().split()[0]:
            raise Stop("The download of the firmware is damaged, please try again")
        with tarfile.open(packed) as t:
            t.extractall(Path(d, "flash"), filter="data")
        new = Path(d, "flash")
        about = json.loads((new / "manifest.json").read_text())
        if hashlib.sha256((new / "kiste.bin").read_bytes()).hexdigest() != about["sha256"]:
            raise Stop("The firmware does not fit its description")
        shutil.rmtree(dist / "flash", ignore_errors=True)
        shutil.copytree(new, dist / "flash")
        shutil.copy(new / "kiste.bin", Path(d, "firmware.bin"))
        Path(d, "firmware.bin").replace(dist / "firmware.bin")   # first the program, then what announces it
        Path(d, "manifest.json").write_text(json.dumps({**about, "release": True}))
        Path(d, "manifest.json").replace(manifest)
    return True


def flash_folder(settings: Settings) -> Path:
    dist = settings.path("firmware_dir", ROOT / "box/dist")
    built = ROOT / "box/firmware/build"
    if (built / "flash_args").exists():
        return built
    if newest(dist) and (dist / "flash/flash_args").exists():
        return dist / "flash"
    raise Stop("There is no firmware to download. Build it, that needs Docker: box/build.sh")


if not WINDOWS:
    import termios
    import tty


def ports() -> list[str]:
    if WINDOWS:
        from serial.tools.list_ports import comports
        return sorted(p.device for p in comports() if p.vid == ESPRESSIF)
    return sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"))


def find_port(seconds: float = 120) -> str:
    if not (found := ports()):
        show("Connect the box to this computer with a USB cable. If nothing happens: many cables can only charge. Or hold the\n"
              "left key while you plug it in.")
        with busy("Waiting for the box"):
            end = time.monotonic() + seconds
            while not (found := ports()) and time.monotonic() < end:
                time.sleep(1)
    if not found:
        raise Stop("No box found on USB. Try again: kiste box")
    if not WINDOWS and not os.access(found[0], os.R_OK | os.W_OK):
        raise Stop(f"You may not use {found[0]}. Run this and log in again:  sudo usermod -aG dialout $USER")
    return found[0]


def esptool(port: str, *args: str, folder: Path | None = None) -> None:
    uvx = program("uvx")   # a new terminal does not always find it
    if not uvx:
        raise Stop("uv is missing. ./install.sh gets it, on Windows install.ps1")
    subprocess.run([uvx, "esptool", "--chip", "esp32s3", "--port", port, *args], cwd=folder, check=True)


def flash(folder: Path, port: str, setup: bool = True) -> None:
    with tempfile.TemporaryDirectory() as d:
        mark = Path(d, "setup.bin")
        mark.write_bytes(SETUP_MARK)
        esptool(port, "write-flash", "@flash_args", *([MARK_AT, str(mark)] if setup else []), folder=folder)


def complete(copy: Path) -> bool:
    """Whether it can be put back. Erased memory is FF everywhere."""
    return copy.exists() and copy.stat().st_size == STORED[1] and len(copy.read_bytes().replace(b"\xff", b"")) > 1000


def erase(port: str, copy: Path) -> None:
    """Never without a complete copy, and never over one that is there: it may be the only one."""
    if copy.exists():
        if not complete(copy):
            raise Stop(f"{copy} is not complete. Nothing was erased. If you do not need it, delete it yourself")
        show(f"There is a copy from before, it stays as it is: {copy}")
    else:
        new = copy.with_suffix(".new")
        new.parent.mkdir(parents=True, exist_ok=True)
        new.unlink(missing_ok=True)
        new.touch(0o600)   # passwords and keys are in there
        esptool(port, "read-flash", hex(STORED[0]), hex(STORED[1]), str(new))
        if not complete(new):
            new.unlink()
            raise Stop("There is nothing stored on the box, or it could not be read. Nothing was erased. For a new box: kiste box")
        new.rename(copy)
        copy.chmod(0o600)
        show(f"What was stored on the box is in {copy}")
    esptool(port, "erase-flash")
    show("Erased. The display stays dark or keeps its last picture until the firmware is on.")


def restore(ask: Ask, port: str, copy: Path) -> int:
    if not complete(copy):
        raise Stop(f"There is no complete copy in {copy}")
    if not ask.on("Put back what was stored on the box before? What it knows now is lost.", False):
        return 1
    esptool(port, "write-flash", hex(STORED[0]), str(copy))
    if ask.on("The box starts again. Does it know its Wi-Fi and servers? Then the copy, with your passwords in it, is deleted.", False):
        copy.unlink()
    else:
        show(f"The copy stays: {copy}")
    return 0


# ------------------------------------------------------------------ settings

class Line:
    """The bytes to the box and back."""

    def __init__(self, port: str):
        self.fd = os.open(port, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        tty.setraw(self.fd)
        mode = termios.tcgetattr(self.fd)
        mode[2] = mode[2] & ~termios.HUPCL | termios.CLOCAL   # closing must not restart the box
        termios.tcsetattr(self.fd, termios.TCSANOW, mode)

    def write(self, data: bytes) -> None:
        os.write(self.fd, data)

    def read(self, seconds: float) -> bytes:
        """What is there, b"" = nothing came."""
        return os.read(self.fd, 4096) if select.select([self.fd], [], [], seconds)[0] else b""

    def close(self) -> None:
        os.close(self.fd)


class WindowsLine:
    def __init__(self, port: str):
        import serial
        self.port = serial.Serial(None, 115200, timeout=0, write_timeout=5)
        self.port.dtr = self.port.rts = False   # opening must not restart the box
        self.port.port = port
        self.port.open()

    def write(self, data: bytes) -> None:
        self.port.write(data)

    def read(self, seconds: float) -> bytes:
        self.port.timeout = seconds
        first = self.port.read(1)
        return first + self.port.read(self.port.in_waiting) if first else b""

    def close(self) -> None:
        self.port.close()


class Box:
    """The setup of the box over USB: one line of JSON each way, marked, because its log comes the same way."""

    def __init__(self, port: str):
        self.port, self.line, self._rest = port, None, b""

    def close(self) -> None:
        if self.line:
            try:
                self.line.close()
            except OSError:   # it is unplugged
                pass
        self.line, self._rest = None, b""

    def ask(self, request: dict, seconds: float = 8) -> dict | None:
        """The answer, or None if there was none."""
        try:
            if not self.line:
                self.line = (WindowsLine if WINDOWS else Line)(self.port)
            self._rest = b""
            self.line.write(b"\nKISTE " + json.dumps(request, ensure_ascii=False).encode() + b"\n")
            end = time.monotonic() + seconds
            while (left := end - time.monotonic()) > 0:
                data = self.line.read(left)
                if not data:
                    break
                *lines, self._rest = (self._rest + data).split(b"\n")
                for line in lines:
                    if line.startswith(b"KISTE {"):
                        try:
                            return json.loads(line[6:])
                        except ValueError:   # the log came in between
                            return None
        except OSError:   # it restarts and is gone for a moment
            self.close()
        return None

    def wait(self, seconds: float) -> dict:
        """Its state, as soon as it shows the setup."""
        end = time.monotonic() + seconds
        while time.monotonic() < end:
            state = self.ask({"op": "state"}, 2)
            if state and "nets" in state:
                return state
            time.sleep(0.5)
        raise Stop("The box does not answer. On its display tap Settings, then Setup (with the pencil), leave that\n"
                   "page open, and: kiste box --settings")

    def change(self, **request) -> str:
        """"" = done, otherwise what is wrong."""
        for _ in range(3):   # the same change again does no harm
            answer = self.ask(request)
            if answer is not None:
                return answer.get("error", "")
        return "no answer"


def choose_wifi(ask: Ask, box: Box, state: dict, home: bool = True) -> None:
    known = [n["ssid"] for n in state["nets"]]
    seen = [s for s in state.get("seen", []) if s]
    if known and not ask.on(f"The box knows {', '.join(known[:3])}. Add a Wi-Fi or change a password?", False):
        return
    name = ask.choice("Which Wi-Fi? The box only sees networks with 2.4 GHz",
                      [(s, s) for s in seen[:12]] + [("", "another one")], seen[0] if seen else "") or ask.text("Name of the Wi-Fi")
    stored = next((n for n in state["nets"] if n["ssid"] == name), {})   # only the password changes, not when it uses WireGuard
    while True:
        password = ask.secret(f"Password of {name} (goes to the box only)")
        error = box.change(op="net_set", ssid=name, pwd=password, open=not password,
                           home=stored.get("home", home), tunnel=stored.get("tunnel", False))
        if not error:
            return
        show(ERRORS.get(error, f"The box says: {error}"))


class Target(NamedTuple):
    """The server that the box is going to talk to."""
    url: str
    token: str
    place: str = ""


def answers(url: str, path: str, token: str = "") -> int:
    """The HTTP status, 0 = nobody there."""
    try:
        with _direct.open(urllib.request.Request(url + path, headers={"Authorization": f"Bearer {token}"} if token else {}), timeout=8) as r:
            return r.status
    except urllib.error.HTTPError as e:
        return e.code
    except (OSError, ValueError):
        return 0


def another_server(ask: Ask, typed: str) -> Target:
    """The line of `kiste connect` there, or only the address, then it asks for the token. Tries both, before anything on the box is touched."""
    from .connect import parts   # it needs this file
    url, given = parts(typed) or (typed.strip().rstrip("/"), None)
    url = url if "://" in url else f"http://{url}"
    if answers(url, "/health") != 200:
        raise Stop(f"No Kiste Server answers at {url}. The address looks like http://ADDRESS:10041, `kiste connect` shows it there")

    def about_token(typed: str) -> tuple[str, str]:
        token = typed.strip()
        if answers(url, "/api/jobs?limit=1", token) != 200:
            raise Stop("The server does not accept this token. It is in .env there, after KISTE_TOKEN=")
        return token, ""
    token = about_token(given)[0] if given else ask.secret("Token of that server (goes to the box only)", about_token)
    place = ask.choice("Where is that server?", [("home", "At home"), ("work", "At work"), ("cloud", "In a data centre"), ("other", "Somewhere else")], "home")
    return Target(url, token, place)


def give_settings(ask: Ask, box: Box, settings: Settings, target: Target | None = None) -> int:
    """Returns the place of the server in the list of the box. It reports only to the first one, 0."""
    with busy("Waiting for the box"):
        state = box.wait(90)
    elsewhere = target is not None
    target = target or Target(address(settings.int("port", 10041)), settings.str("token"), settings.str("place"))
    url = target.url
    servers = state.get("servers", [])   # a new one goes to the end, the box does not accept gaps
    index = next((i for i, s in enumerate(servers) if s.get("url") == url), len(servers))
    known = servers[index] if index < len(servers) else {}
    place = target.place or known.get("place", "home")
    choose_wifi(ask, box, state, place == "home")   # that one is preferred over others
    language = settings.str("language", "en")
    name = known.get("name") or PLACES.get(language, PLACES["en"]).get(place, "")
    if not name or not known and name in [s.get("name") for s in servers]:   # two of the same would be no help
        name = (urlsplit(url).hostname if elsewhere else socket.gethostname().partition(".")[0])[:23]
    for request in ({"op": "server_set", "index": index, "name": name, "url": url,
                     "token": target.token, "place": place}, {"op": "lang_set", "lang": language}, {"op": "finish"}):
        if error := box.change(**request):
            raise Stop(f"The box did not accept it ({request['op']}: {error})")
    return index


def wait_until_it_reports(settings: Settings, since: float, seconds: float = 90) -> dict | None:
    """The box asks its server for updates right after it is connected."""
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        try:
            seen = json.loads((settings.data / "box.json").read_text())
            if datetime.fromisoformat(seen["seen"]).timestamp() >= int(since):
                return seen
        except (OSError, ValueError, KeyError):
            pass
        time.sleep(1)
    return None


def needs_server(settings: Settings, seconds: float = 300) -> None:
    """For kiste phone as well. The box looks for it only once after its start. If nobody answers then, the setup looks broken."""
    client = Client(settings)
    if client.healthy():
        return
    show("Kiste Server is not running on this computer, but it is needed now. Start it in another window:  kiste serve")
    with busy("Waiting for Kiste Server"):
        if not client.wait_healthy(seconds):
            raise Stop("It still does not run. What is wrong: kiste doctor. Then try again")


def options(args: list[str]) -> argparse.Namespace:
    p = argparse.ArgumentParser(prog="kiste box", description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter, allow_abbrev=False)
    one = p.add_mutually_exclusive_group()
    for name in ("settings", "firmware", "erase", "restore"):
        one.add_argument(f"--{name}", action="store_true")
    p.add_argument("--server", metavar="ADDRESS")
    o = p.parse_args(args)
    if o.server is not None and (o.firmware or o.restore):
        p.error("--server gives settings, --firmware and --restore do not")
    return o


def main(args: list[str]) -> int:
    o = options(args)
    settings, ask = Settings(os.environ, root=ROOT), Ask(False)
    speak(settings.str("language") or system_language())
    copy = settings.data / "box-stored.bin"
    try:
        target = None
        if o.server:
            target = another_server(ask, o.server)
        elif not o.firmware and not o.restore:
            needs_server(settings)
        port = find_port()
        if o.restore:
            return restore(ask, port, copy)
        if not o.settings:
            folder = flash_folder(settings)
            say("Firmware")
            wipe = o.erase
            if not ask.on(f"There is a device at {port}. This erases everything on it, after a copy of its settings. Is that the box?" if wipe else
                          f"There is a device at {port}. This replaces the program on it, its settings stay. Is that the box?", not wipe):
                show("Nothing was changed. If it is not the box: unplug it, connect the box, and start again")
                return 1
            if wipe:
                erase(port, copy)
            flash(folder, port, not o.firmware)
        if o.firmware:
            return 0
        say("Settings of the box")
        show("The box starts again now and opens its setup by itself." if not o.settings else
              "On the box: tap Settings, then Setup, the entry with the pencil. Leave that page open.")
        started, box = time.time(), Box(port)
        try:
            place = give_settings(ask, box, settings, target)
        finally:
            box.close()
        if place:   # updates and reports stay with the first server
            show(f"The box knows this server now, as number {place + 1}. Tap Server on its start screen to choose it.")
            return 0
        show("The box has everything.")
        if target:   # it reports there, not here
            show(f"It connects to {target.url} now. Press its button and ask something.")
            if o.erase:
                show(RESTORE_HINT)
            return 0
        with busy("Waiting until the box reports here"):
            seen = wait_until_it_reports(settings, started)
        if seen:
            show(f"It is connected, version {seen['version']}.")
            with talking("Hello!", "Press the button and ask me something."):
                pass
            if not settings.str("speaker.check"):
                show(f'It answers everybody. Only you? Say to it: "{registry.language(settings).LEARN_VOICE_EXAMPLE}"')
            if o.erase:
                show(RESTORE_HINT)
            return 0
        show("It has not reported yet. Its display says why: is the password right, does the Wi-Fi have 2.4 GHz, does a firewall on this\n"
              "computer block the port? Change something: kiste box --settings")
        return 1
    except Stop as e:
        wrong(e)
    except subprocess.CalledProcessError:
        wrong("That did not work. Unplug the box, hold its left key while you plug it in again, then: kiste box")
    except EOFError:
        wrong("This asks questions, so it needs a terminal")
    return 1
