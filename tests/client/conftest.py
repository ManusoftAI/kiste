"""The whole way: the real app in its window, pressed with real keys and spoken to through a microphone, asks a real server.
tests/client/run.sh builds the app and starts this. Only the ends are pretended: the agent and the recognition, see tests/flow."""
import json
import os
import subprocess
import sys
import time
import urllib.error
import urllib.request
import uuid
from pathlib import Path

import numpy as np
import pytest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "flow"))
from harness import OWNER, TOKEN, Kiste, free_port, tone_wav  # noqa: E402

APP = os.environ.get("KISTE_TEST_APP", "")
IMAGE = "kiste-client-test"
collect_ignore = [] if APP else ["test_app.py"]


def until(what, seconds=15.0):
    """Waits for it and returns it."""
    end = time.monotonic() + seconds
    while not (it := what()):
        assert time.monotonic() < end, f"it never came: {what.__code__.co_consts}"
        time.sleep(0.05)
    return it


class Desk:
    """A computer with the app on it."""

    def __init__(self, tmp: Path):
        self.home, self.name = tmp / "home", f"kiste-desk-{uuid.uuid4().hex[:8]}"
        self.home.mkdir()
        self.port, self.session = free_port(), ""
        env = {"HOME": "/desk/home", "DISPLAY": ":9", "XDG_RUNTIME_DIR": "/desk/home/run", "PATH": "/desk/home/bin:/opt/tools/bin:/usr/bin:/bin", "LANG": "C.UTF-8", "LANGUAGE": "en",
               "WEBKIT_DISABLE_COMPOSITING_MODE": "1", "KISTE_INSTALLER": "/desk/installer", "LLVM_PROFILE_FILE": f"/cov/{self.name}-%c%p.profraw"}
        (tmp / "passwd").write_text(f"root:x:0:0::/root:/bin/bash\ndesk:x:{os.getuid()}:{os.getgid()}::/desk/home:/bin/bash\n")   # D-Bus wants to know who that is
        folder = os.environ.get("KISTE_TEST_COVERAGE") or str(tmp)
        subprocess.run(["docker", "run", "-d", "--rm", "--init", "--name", self.name, "--network", "host", "--shm-size", "256m", "-u", f"{os.getuid()}:{os.getgid()}",
                        "-v", f"{tmp}:/desk", "-v", f"{tmp}/passwd:/etc/passwd:ro", "-v", f"{HERE}:/tests:ro", "-v", f"{Path(APP).parent}:/app:ro", "-v", f"{folder}:/cov",
                        *(x for k, v in env.items() for x in ("-e", f"{k}={v}")), IMAGE, "bash", "/tests/desk.sh", str(self.port), str(free_port())],
                       check=True, capture_output=True)
        until(lambda: self.reach("GET", "/status"), 30)

    # ---- in the container
    def run(self, *cmd: str, **more) -> str:
        return subprocess.run(["docker", "exec", "-i", self.name, *cmd], check=True, capture_output=True, text="input" not in more, timeout=30, **more).stdout

    def say(self, seconds: float = 1.5, pitch: int = OWNER) -> None:
        """Into the microphone."""
        self.run("paplay", "-d", "voice", "/dev/stdin", input=tone_wav(pitch, seconds))

    def loudness(self, seconds: float = 0.4) -> float:
        """What comes out of the speaker just now, 0 to 1."""
        raw = self.run("timeout", str(seconds + 0.2), "bash", "-c", f"parec -d loud.monitor --raw --format=s16le --rate=16000 --channels=1 --latency-msec=20 | head -c {int(seconds * 32000)}", input=b"")
        samples = np.frombuffer(raw[:len(raw) // 2 * 2], "<i2") / 32768
        return float(np.sqrt((samples ** 2).mean())) if len(samples) else 0.0

    def keys(self, what: str, keys: str) -> None:
        """what: keydown, keyup or key. Pressed as by hand, whatever program is in front."""
        self.run("xdotool", what, keys)

    def window(self) -> str:
        """Its number if it can be seen."""
        out = subprocess.run(["docker", "exec", self.name, "xdotool", "search", "--onlyvisible", "--name", "^Kiste$"], capture_output=True, text=True).stdout.split()
        return out[-1] if out else ""

    def running(self) -> bool:
        return subprocess.run(["docker", "exec", self.name, "pidof", "kiste-desktop"], capture_output=True).returncode == 0

    def mouse(self, x: int, y: int, *then: str) -> None:
        """x, y as in the drawing: 480 by 480."""
        self.run("xdotool", "mousemove", "--window", self.window(), str(x // 2), str(y // 2), *then)

    def shot(self, file: str) -> None:
        (self.home.parent / file).write_bytes(self.run("import", "-window", "root", "png:-", input=b""))

    def log(self) -> str:
        return (self.home / "app.log").read_text()

    @property
    def config(self) -> Path:
        return self.home / ".config/io.github.manusoftai.kiste"

    # ---- the window
    def reach(self, method: str, path: str, body=None):
        data = None if body is None else json.dumps(body).encode()
        try:
            with urllib.request.urlopen(urllib.request.Request(f"http://127.0.0.1:{self.port}{path}", data, {"Content-Type": "application/json"}, method=method), timeout=40) as r:
                return json.load(r)
        except urllib.error.HTTPError as e:
            raise AssertionError(e.read().decode()) from None
        except OSError:
            return None

    def start(self, *args: str) -> None:
        wants = {"capabilities": {"alwaysMatch": {"tauri:options": {"application": "/app/" + Path(APP).name, "args": list(args)}}}}
        self.session = self.reach("POST", "/session", wants)["value"]["sessionId"]
        until(lambda: self.js("return typeof view === 'object' && document.readyState === 'complete' && !!document.querySelector('#modes button')"))

    def end(self) -> None:
        if self.session:
            self.reach("DELETE", f"/session/{self.session}")
        self.session = ""

    def js(self, script: str, *args):
        return self.reach("POST", f"/session/{self.session}/execute/sync", {"script": script, "args": list(args)})["value"]

    def ask(self, command: str, **args):
        """What the program behind the window answers."""
        done = self.reach("POST", f"/session/{self.session}/execute/async", {
            "script": "const [c, a, done] = arguments; window.__TAURI__.core.invoke(c, a).then(v => done({ok: v}), e => done({error: String(e)}))", "args": [command, args]})["value"]
        return done if "error" in done else done["ok"]

    @property
    def view(self) -> dict:
        return self.js("return view")

    def state(self, *names: str, **more) -> dict:
        """Waits until it is there."""
        def there():
            v = self.view
            return v["state"] in names and v
        try:
            return until(there, **more)
        except AssertionError:
            raise AssertionError(f"{self.view}, wanted {names}\n{self.log()[-2000:]}") from None

    def click(self, selector: str, nth: int = 0) -> None:
        until(lambda: self.js("const e = document.querySelectorAll(arguments[0])[arguments[1]]; if (!e) return false; e.click(); return true", selector, nth))

    def text(self, selector: str) -> str:
        return self.js("return document.querySelector(arguments[0])?.textContent || ''", selector)

    def close(self) -> None:
        try:
            self.end()
        finally:
            subprocess.run(["docker", "stop", "-t", "3", self.name], capture_output=True)


@pytest.fixture
def server():
    with Kiste() as it:
        (it.ctl / "says").write_text("Wie ist das Wetter?")
        it.link = f"{it.url}#{TOKEN}"
        yield it


@pytest.fixture
def desk(tmp_path):
    it = Desk(tmp_path)
    try:
        yield it
    finally:
        it.close()


@pytest.fixture
def app(desk, server):
    """Set up already, with this server."""
    desk.config.mkdir(parents=True)
    (desk.config / "connect.json").write_text(json.dumps({"name": "", "place": "home", "link": {"url": server.url, "token": TOKEN}}))
    desk.start()
    until(lambda: desk.js("return servers.length"))
    desk.server = server
    return desk
