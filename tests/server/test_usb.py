"""kiste box: the box over USB, with a box made of a pseudo terminal."""
import hashlib
import io
import json
import os
import pty
import re
import shutil
import subprocess
import tarfile
import threading
import time
from pathlib import Path

import pytest

from conftest import ROOT
from kiste import usb
from kiste.settings import Settings
from kiste.terminal import Ask, Stop


CJSON = ROOT / "box/firmware/managed_components/espressif__cjson/cJSON"


class FakeBox(threading.Thread):
    """Answers like box_setup.c, and logs in between like the real one."""

    def __init__(self, deaf=0, errors=(), answer=None):
        super().__init__(daemon=True)
        self.master, slave = pty.openpty()
        self.port, self._slave = os.ttyname(slave), slave
        self.got, self.deaf, self.errors, self.answer = [], deaf, dict(errors), answer
        self.start()

    def run(self):
        rest = b""
        while True:
            try:
                rest += os.read(self.master, 4096)
            except OSError:
                return
            *lines, rest = rest.split(b"\n")
            for line in filter(lambda x: x.startswith(b"KISTE "), lines):
                request = json.loads(line[6:])
                if self.deaf:
                    self.deaf -= 1
                    os.write(self.master, b"I (512) boot: starting\r\n")
                    continue
                self.got.append(request)
                answer = self.answer(request) if self.answer else {"nets": [], "seen": ["Home net", "Neighbour"], "servers": [], "version": "1"} if request["op"] == "state" else \
                    {"error": e} if (e := self.errors.pop(request["op"], "")) else {"ok": True}
                os.write(self.master, b"I (999) wifi: noise\nKISTE " + json.dumps(answer).encode() + b"\nI (1000) more noise\n")


def talk(monkeypatch, tmp_path, fake, *answers, **env):
    it = iter(answers)
    monkeypatch.setattr("builtins.input", lambda _: next(it))
    monkeypatch.setattr("getpass.getpass", lambda _: next(it))
    monkeypatch.setattr(usb, "address", lambda port: f"http://192.168.1.2:{port}")
    box = usb.Box(fake.port)
    usb.give_settings(Ask(False), box, Settings({"KISTE_TOKEN": "tok", "KISTE_LANGUAGE": "de", **env}, root=tmp_path))
    box.close()
    return fake.got


def test_the_box_gets_everything(monkeypatch, tmp_path):
    got = talk(monkeypatch, tmp_path, FakeBox(deaf=2), "1", "secret123")
    assert [g["op"] for g in got] == ["state", "net_set", "server_set", "lang_set", "finish"]
    assert got[1] == {"op": "net_set", "ssid": "Home net", "pwd": "secret123", "open": False, "home": True, "tunnel": False}
    assert (got[2]["url"], got[2]["token"], got[2]["index"], got[3]["lang"]) == ("http://192.168.1.2:10041", "tok", 0, "de")


@pytest.mark.parametrize("env, known, name, place", [
    ({"KISTE_PLACE": "work"}, [], "Firma", "work"),
    ({"KISTE_PLACE": "work", "KISTE_LANGUAGE": "en"}, [("Home", "home")], "Work", "work"),
    ({"KISTE_PLACE": "home"}, [("Zuhause", "home")], "MacBook", "home"),
    ({"KISTE_PLACE": "other"}, [], "MacBook", "other"),
    ({}, [("Mine", "cloud", "http://192.168.1.2:10041")], "Mine", "cloud"),   # chosen on the box, nothing said here
])
def test_the_place_of_the_server(monkeypatch, tmp_path, env, known, name, place):
    """Every server was called home, also the one at work."""
    servers = [{"name": n, "place": p, "url": url[0] if url else "http://192.168.1.9:10041"} for n, p, *url in known]
    fake = FakeBox(answer=lambda r: {"nets": [], "seen": ["Net"], "servers": servers} if r["op"] == "state" else {"ok": True})
    monkeypatch.setattr(usb.socket, "gethostname", lambda: "MacBook.local")
    got = {g["op"]: g for g in talk(monkeypatch, tmp_path, fake, "1", "secret123", **env)}
    assert (got["server_set"]["name"], got["server_set"]["place"], got["net_set"]["home"]) == (name, place, place == "home")


def test_a_wrong_password_is_asked_again(monkeypatch, tmp_path, capsys):
    got = talk(monkeypatch, tmp_path, FakeBox(errors={"net_set": "pwd"}), "3", "Hidden", "short", "long enough")
    assert [g["pwd"] for g in got if g["op"] == "net_set"] == ["short", "long enough"] and got[1]["ssid"] == "Hidden"
    shown = capsys.readouterr().out
    assert "8 to 64" in shown and "long enough" not in shown


def test_a_second_server_is_added_and_nobody_waits_for_a_report(monkeypatch, tmp_path, capsys):
    """The box only reports to its first server: the setup waited in vain and called it an error."""
    def answer(request):
        first = {"name": "Zuhause", "url": "http://192.168.1.9:10041"}
        return {"nets": [{"ssid": "Home net"}], "seen": [], "servers": [first]} if request["op"] == "state" else {"ok": True}
    fake = FakeBox(answer=answer)
    monkeypatch.setattr(usb, "find_port", lambda: fake.port)
    monkeypatch.setattr(usb, "address", lambda port: f"http://192.168.1.2:{port}")
    monkeypatch.setattr(usb.socket, "gethostname", lambda: "MacBook.local")
    monkeypatch.setattr(usb, "needs_server", lambda *_: None)
    monkeypatch.setattr(usb, "wait_until_it_reports", lambda *_: pytest.fail("waits"))
    monkeypatch.setattr("builtins.input", lambda _: "")
    monkeypatch.setenv("KISTE_LANGUAGE", "de")
    assert usb.main(["--settings"]) == 0 and "als Nummer 2" in capsys.readouterr().out
    added = next(g for g in fake.got if g["op"] == "server_set")
    assert (added["index"], added["name"]) == (1, "MacBook")


def test_the_mark_for_the_setup_fits_the_box():
    """After new firmware a box with settings started as usual, and the setup over USB waited in vain."""
    box = ROOT / "box/firmware"
    assert json.dumps(usb.SETUP_MARK.decode()) in (box / "components/box_service/box_setup.c").read_text()
    name, *_, at, size = next(re.split(r",\s*", x.strip(", ")) for x in (box / "partitions.csv").read_text().splitlines() if x.startswith("model,"))
    assert int(at, 16) == int(usb.MARK_AT, 16)
    assert not re.search(r"\b0x110000\b", "".join(p.read_text() for p in box.glob("sdkconfig.defaults*")))


def test_without_a_server_nothing_is_set_up(monkeypatch, tmp_path, capsys):
    """The setup went through, then waited 90 seconds for a report that nobody could receive."""
    s = Settings({"KISTE_PORT": "1", "KISTE_TOKEN": "t"}, root=tmp_path)
    with pytest.raises(Stop, match="doctor"):
        usb.needs_server(s, 0)
    assert "kiste serve" in capsys.readouterr().out
    monkeypatch.setattr(usb, "needs_server", lambda *_: (_ for _ in ()).throw(Stop("no server")))
    monkeypatch.setattr(usb, "find_port", lambda: pytest.fail("goes on"))
    assert usb.main([]) == 1 and usb.main(["--erase"]) == 1


def test_only_known_options(monkeypatch):
    """A typing error must not end in flashing."""
    monkeypatch.setattr(usb, "find_port", lambda: pytest.fail("goes on"))
    for args in (["--restor"], ["--erase", "--settings"], ["--firmware", "--server", "x"], ["erase"]):
        with pytest.raises(SystemExit):
            usb.main(args)


def test_a_server_on_another_computer(monkeypatch, tmp_path, capsys):
    """The cable is on one computer, the server runs on another: the box got the one with the cable."""
    monkeypatch.setenv("KISTE_LANGUAGE", "en")
    fake = FakeBox()
    monkeypatch.setattr(usb, "find_port", lambda: fake.port)
    monkeypatch.setattr(usb, "needs_server", lambda *_: pytest.fail("nothing has to run here"))
    monkeypatch.setattr(usb, "wait_until_it_reports", lambda *_: pytest.fail("it reports there"))
    monkeypatch.setattr(usb, "answers", lambda url, path, token="": 0 if "20" not in url else 200 if path == "/health" or token == "right" else 401)
    assert usb.main(["--settings", "--server", "192.168.1.99:10041"]) == 1 and "No Kiste Server answers" in capsys.readouterr().err
    secrets, typed = iter(["wrong", "right", "wifi-password"]), iter(["2", "1"])
    monkeypatch.setattr("getpass.getpass", lambda _: next(secrets))
    monkeypatch.setattr("builtins.input", lambda _: next(typed))
    assert usb.main(["--settings", "--server", "192.168.1.20:10041/"]) == 0
    got = {g["op"]: g for g in fake.got}
    assert {k: got["server_set"][k] for k in ("url", "token", "place", "name")} == \
        {"url": "http://192.168.1.20:10041", "token": "right", "place": "work", "name": "Work"}
    shown = capsys.readouterr().out
    assert "does not accept" in shown and "right" not in shown
    fake.got.clear()   # the whole line of `kiste connect` there: it does not ask for the token
    secrets, typed = iter(["wifi-password"]), iter(["2", "1"])
    assert usb.main(["--settings", "--server", "http://192.168.1.20:10041#right"]) == 0
    got = {g["op"]: g for g in fake.got}
    assert (got["server_set"]["url"], got["server_set"]["token"]) == ("http://192.168.1.20:10041", "right")
    assert usb.main(["--settings", "--server", "http://192.168.1.20:10041#wrong"]) == 1 and "does not accept" in capsys.readouterr().err


@pytest.fixture
def chip(monkeypatch):
    """Stands in for esptool: remembers the calls, a read gives `chip.stored`."""
    calls = []

    def run(port, *args, folder=None):
        calls.append(args)
        if args[0] == "read-flash":
            Path(args[-1]).write_bytes(run.stored)
    run.calls, run.stored = calls, b"set" * 2000 + b"\xff" * (usb.STORED[1] - 6000)
    monkeypatch.setattr(usb, "esptool", run)
    return run


def test_erases_only_with_a_copy(chip, tmp_path):
    copy = tmp_path / "data/copy.bin"
    for chip.stored in (b"\xff" * usb.STORED[1], b"cut off" * 1000):
        with pytest.raises(Stop, match="Nothing was erased"):
            usb.erase("/dev/x", copy)
    assert [c[0] for c in chip.calls] == ["read-flash"] * 2 and not list(copy.parent.iterdir())
    chip.stored = good = b"set" * 2000 + b"\xff" * (usb.STORED[1] - 6000)
    usb.erase("/dev/x", copy)
    assert chip.calls[-1] == ("erase-flash",) and copy.read_bytes() == good and copy.stat().st_mode & 0o777 == 0o600
    chip.stored = b"new" * 2000 + b"\xff" * (usb.STORED[1] - 6000)   # a second time: the first copy is the valuable one
    usb.erase("/dev/x", copy)
    assert copy.read_bytes() == good and [c[0] for c in chip.calls[-2:]] == ["erase-flash"] * 2
    copy.write_bytes(b"broken")
    with pytest.raises(Stop, match="Nothing was erased"):
        usb.erase("/dev/x", copy)
    assert copy.read_bytes() == b"broken"


def test_puts_the_copy_back(chip, monkeypatch, tmp_path):
    copy, answers = tmp_path / "copy.bin", iter(["n", "y", "n", "y", "y"])
    monkeypatch.setattr("builtins.input", lambda _: next(answers))
    with pytest.raises(Stop, match="no complete copy"):
        usb.restore(Ask(False), "/dev/x", copy)
    copy.write_bytes(chip.stored)
    assert usb.restore(Ask(False), "/dev/x", copy) == 1 and not chip.calls
    assert usb.restore(Ask(False), "/dev/x", copy) == 0 and copy.exists()
    assert usb.restore(Ask(False), "/dev/x", copy) == 0 and not copy.exists()
    assert chip.calls == [("write-flash", hex(usb.STORED[0]), str(copy))] * 2


def test_the_copy_holds_all_settings_of_the_box():
    rows = [re.split(r",\s*", x.strip(", ")) for x in (ROOT / "box/firmware/partitions.csv").read_text().splitlines() if x and x[0] != "#"]
    nvs = [(int(at, 16), int(size[:-1]) * 1024) for _, _, kind, at, size, *_ in rows if kind == "nvs"]
    assert nvs[0][0] == usb.STORED[0] and nvs[-1][0] + sum(nvs[-1][1:]) == sum(usb.STORED) and len(nvs) == 2


def test_a_refused_server_is_an_error(monkeypatch, tmp_path):
    with pytest.raises(Stop, match="server_set"):
        talk(monkeypatch, tmp_path, FakeBox(errors={"server_set": "token"}), "1", "secret123")


def test_no_box_there(tmp_path):
    with pytest.raises(Stop, match="Setup"):
        usb.Box(str(tmp_path / "nothing")).wait(0.2)


def test_waits_for_the_first_report(tmp_path):
    s = Settings({"KISTE_DATA": str(tmp_path)}, root=tmp_path)
    file = tmp_path / "box.json"
    file.write_text(json.dumps({"seen": "2020-01-01T00:00:00+00:00", "version": "old"}))
    assert usb.wait_until_it_reports(s, time.time(), 0.1) is None
    file.write_text(json.dumps({"seen": "2099-01-01T00:00:00+00:00", "version": "new"}))
    assert usb.wait_until_it_reports(s, time.time(), 0.1)["version"] == "new"


@pytest.mark.skipif(not (CJSON / "cJSON.c").exists() or not shutil.which("gcc"), reason="needs gcc and box/idf.sh reconfigure")
def test_with_the_real_code_of_the_box(monkeypatch, tmp_path):
    """Names of requests and fields fit box_config/setup_api.c."""
    c, program = ROOT / "box/firmware/components", tmp_path / "box"
    subprocess.run(["gcc", "-std=gnu17", "-w", "-D_GNU_SOURCE", '-DRQ_ROOT="x"', '-DSDLOG_ROOT="x"', "-DBOX_STATUS_REPORT=0",
                    *(f"-I{p}" for p in (ROOT / "tests/box/stubs", ROOT / "tests/box", CJSON, c / "box_config/include", c / "UsageApp", c / "../main")),
                    "-o", program, ROOT / "tests/page/page.c", CJSON / "cJSON.c", "-lm"], check=True)
    code = subprocess.Popen([program], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)

    def ask(request):
        code.stdin.write(json.dumps(request) + "\n")
        code.stdin.flush()
        return json.loads(code.stdout.readline())
    fake = FakeBox(answer=ask)
    talk(monkeypatch, tmp_path, fake, "1", "Garden net", "short", "long enough")
    state = ask({"op": "state"})
    code.kill()
    assert [(n["ssid"], n["home"], n["secret"]) for n in state["nets"]] == [("Garden net", True, True)]
    assert [(s["name"], s["url"], s["place"]) for s in state["servers"]] == [("Zuhause", "http://192.168.1.2:10041", "home")] and state["restart"]   # for the language


def release(folder, version, program=b"program", sha=None):
    folder.mkdir(exist_ok=True)
    about = json.dumps({"version": version, "size": len(program), "sha256": hashlib.sha256(program).hexdigest()}).encode()
    with tarfile.open(folder / "kiste-firmware.tar.gz", "w:gz") as t:
        for name, data in {"kiste.bin": program, "manifest.json": about, "flash_args": b"0x0 kiste.bin"}.items():
            info = tarfile.TarInfo(name)
            info.size = len(data)
            t.addfile(info, io.BytesIO(data))
    digest = sha or hashlib.sha256((folder / "kiste-firmware.tar.gz").read_bytes()).hexdigest()
    (folder / "kiste-firmware.tar.gz.sha256").write_text(f"{digest}  kiste-firmware.tar.gz\n")


def test_published_firmware(tmp_path, monkeypatch):
    web, dist = tmp_path / "web", tmp_path / "dist"
    monkeypatch.setattr(usb, "RELEASE", f"file://{web}/kiste-firmware.tar.gz")
    assert usb.newest(dist) is False and not (dist / "manifest.json").exists()   # nothing published yet
    release(web, "1")
    assert usb.newest(dist) and json.loads((dist / "manifest.json").read_text())["version"] == "1"
    assert (dist / "firmware.bin").read_bytes() == b"program" and (dist / "flash/flash_args").exists()
    release(web, "2", b"better")
    assert usb.newest(dist) and (dist / "firmware.bin").read_bytes() == b"better"
    release(web, "3", b"tampered", sha="0" * 64)
    with pytest.raises(Stop, match="damaged"):
        usb.newest(dist)
    assert (dist / "firmware.bin").read_bytes() == b"better"
    (dist / "manifest.json").write_text('{"version": "my own"}')   # built here: stays
    release(web, "4", b"newest")
    assert usb.newest(dist) and (dist / "firmware.bin").read_bytes() == b"better"


def test_firmware_from_the_package_without_a_download(tmp_path, monkeypatch):
    """The package for a computer without Git had none, and `kiste box` ended there."""
    dist = tmp_path / "dist"
    monkeypatch.setattr(usb, "RELEASE", "file:///nowhere/kiste-firmware.tar.gz")
    assert not usb.newest(dist)
    release(dist, "7")
    assert usb.newest(dist) and json.loads((dist / "manifest.json").read_text())["version"] == "7"
    (dist / "kiste-firmware.tar.gz").unlink()
    assert usb.newest(dist)   # offline later on: the one that is there


def test_flash_finds_uvx_outside_of_the_path(tmp_path, monkeypatch):
    calls = []
    monkeypatch.setattr(usb, "program", lambda name: f"/home/x/.local/bin/{name}")
    monkeypatch.setattr(usb.subprocess, "run", lambda cmd, **_: calls.append((cmd, open(cmd[-1], "rb").read() if cmd[-1].endswith("setup.bin") else b"")))
    usb.flash(tmp_path, "/dev/x")
    assert calls[0][0][0] == "/home/x/.local/bin/uvx" and calls[0][0][-2] == usb.MARK_AT and calls[0][1] == usb.SETUP_MARK
    usb.flash(tmp_path, "/dev/x", setup=False)
    assert calls[1][0][-1] == "@flash_args"
    monkeypatch.setattr(usb, "program", lambda name: "")
    with pytest.raises(Stop, match="uv is missing"):
        usb.flash(tmp_path, "/dev/x")


def test_own_data_is_found_in_a_firmware(tmp_path):
    """A published firmware must not hold Wi-Fi, token or WireGuard key of whoever built it."""
    import importlib.util
    spec = importlib.util.spec_from_file_location("find_secrets", ROOT / "install/find_secrets.py")
    tool = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(tool)
    for name, text in {".env": 'KISTE_TOKEN="abcdef0123"\nBOX_LANG=de\n', "config/box.env": "export BOX_HOME_SSID=My Wi-Fi\n",
                       "config/private-words.txt": "smith\n", "box/wireguard-box.conf": "[Interface]\nPrivateKey = QUJD=\nAddress = 10.0.0.7/32\n"}.items():
        (tmp_path / name).parent.mkdir(exist_ok=True)
        (tmp_path / name).write_text(text)
    file = tmp_path / "x.bin"
    for data, place in ((b"\0abcdef0123\0", "KISTE_TOKEN"), (b"..My Wi-Fi", "BOX_HOME_SSID"), (b"QUJD=", "PrivateKey"), (b"10.0.0.7/32", "Address"), (b"Smith", "Smith")):
        file.write_bytes(data)
        assert any(place in x for x in tool.found(tmp_path, [file])), place
    file.write_bytes(b"de en Home harmless")
    assert tool.found(tmp_path, [file]) == []


@pytest.mark.parametrize("known", [{"home": False, "tunnel": True}, {"home": True, "tunnel": False}])
def test_a_new_password_changes_nothing_else(monkeypatch, tmp_path, known):
    """The Wi-Fi lost its "only through WireGuard", and the box would have sent token and recordings openly there."""
    fake = FakeBox(answer=lambda r: {"nets": [{"ssid": "Cafe", **known}], "seen": ["Cafe"], "servers": []} if r["op"] == "state" else {"ok": True})
    got = next(g for g in talk(monkeypatch, tmp_path, fake, "y", "1", "new password") if g["op"] == "net_set")
    assert (got["pwd"], got["home"], got["tunnel"]) == ("new password", known["home"], known["tunnel"])
