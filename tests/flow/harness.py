"""Black-box harness: starts a real server process and talks to it over HTTP only, like the box and the phone do.

Nothing inside the server is patched. Only the outer edges are fake: the agent programs (`claude`, `docker`), the model
libraries (tests/flow/stubs, first on PYTHONPATH) and the Pocket TTS service. So the same scenarios run unchanged against
any version of the server, and what they record can be compared byte by byte (tests/flow/golden).
"""
from __future__ import annotations

import fcntl
import hashlib
import http.server
import io
import json
import os
import re
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import uuid
import wave
from pathlib import Path

import numpy as np

HERE = Path(__file__).resolve().parent
ROOT = Path(os.environ.get("FLOW_ROOT", HERE.parents[1])).resolve()
APP = os.environ.get("FLOW_APP", "app:app")
TOKEN = "flow-token"
OWNER, STRANGER, DOUBTFUL = 850, 100, 320   # pitch in Hz = similarity * 1000, see stubs/sherpa_onnx
UUID = re.compile(r"[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}")
VOLATILE = {"created", "updated", "timings", "age_s", "last_used", "seen", "at", "owner", "foreign", "ip", "recorded_at"}

CONFIG = """
[owner]
name = "Alex"
instructions = "owner.md"
[kids]
enabled = true
[access_points]
020000000001 = "attic"
"""


_ports = iter(range(21000, 32000))   # below the range the system hands out to clients
_reserved = []


def free_port() -> int:
    """Reserved for this process by a lock file, so that several test runs can go on at the same time."""
    while True:
        port = next(_ports)
        lock = open(Path(tempfile.gettempdir()) / f"kiste-flow-{os.getuid()}-{port}.lock", "w")
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            with socket.socket() as s:
                s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
                s.bind(("127.0.0.1", port))
        except OSError:
            lock.close()
            continue
        _reserved.append(lock)
        return port


def tone_wav(pitch: float, seconds: float, quiet: bool = False) -> bytes:
    """A recording: one pure tone plus one random sample, so that every recording is unique."""
    n = int(seconds * 16000)
    pcm = (np.sin(np.arange(n) / 16000 * 2 * np.pi * pitch) * (300 if quiet else 9000)).astype("<i2")
    pcm[:4] = np.frombuffer(os.urandom(4), "i1")
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(pcm.tobytes())
    return buf.getvalue()


class Pocket(threading.Thread):
    """Fake Pocket TTS: a WAV with a placeholder length in its header, like the real service."""

    def __init__(self, ctl: Path):
        super().__init__(daemon=True)
        self.broken = False
        pocket = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_POST(self):
                form = urllib.parse.parse_qs(self.rfile.read(int(self.headers["Content-Length"])).decode())
                with (ctl / "tts.jsonl").open("a") as f:
                    f.write(json.dumps({"lib": "pocket", "text": form["text"][0], "voice": form.get("voice_url"),
                                        "broken": pocket.broken}, ensure_ascii=False) + "\n")
                body = bytearray(tone_wav(440, 0.3))
                body[4:8] = body[40:44] = b"\xff\xff\xff\xff"
                self.send_response(500 if pocket.broken else 200)
                self.end_headers()
                self.wfile.write(b"" if pocket.broken else body)

            def log_message(self, *_a):
                pass
        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.url = f"http://127.0.0.1:{self.server.server_port}"

    def run(self):
        self.server.serve_forever(poll_interval=0.05)


class Kiste:
    """One server with its own data folder. `log` collects what a scenario saw; `record()` returns it normalised."""

    def __init__(self, **env: str):
        self.tmp = Path(tempfile.mkdtemp(prefix="kiste-flow-"))
        self.ctl, self.data, self.brain = self.tmp / "ctl", self.tmp / "data", self.tmp / "brain"
        for d in ("heard", "replies", "gates", "bin"):
            (self.ctl / d).mkdir(parents=True)
        self.data.mkdir()
        self.brain.mkdir()
        (self.tmp / "home").mkdir()
        (self.tmp / "config").mkdir()
        (self.tmp / "config/kiste.toml").write_text(CONFIG)
        (self.tmp / "config/owner.md").write_text("- a rule of the owner's own")
        for name in ("claude", "docker"):
            shutil.copy(HERE / "bin/fake-agent", self.ctl / "bin" / name)
        (self.data / "speaker-profile.json").write_text(json.dumps({"profiles": {"box": [1.0, 0.0]}}))
        self.pocket = Pocket(self.ctl)
        self.pocket.start()
        self.port = free_port()
        self.url = f"http://127.0.0.1:{self.port}"
        self.env = {
            "PATH": f"{self.ctl / 'bin'}:/usr/bin:/bin", "HOME": str(self.tmp / "home"), "TZ": "Europe/Berlin",
            "LANG": "C.UTF-8", "PYTHONPATH": str(HERE / "stubs"), "PYTHONDONTWRITEBYTECODE": "1",
            "FLOW_CTL": str(self.ctl), "VOICE_DATA": str(self.data), "VOICE_TOKEN": TOKEN,
            "VOICE_BRAIN_DIR": str(self.brain), "VOICE_CLAUDE_BIN": str(self.ctl / "bin/claude"),
            "VOICE_TTS": "pocket", "VOICE_POCKET_URL": self.pocket.url, "VOICE_POCKET_VOICE": "azelma",
            "VOICE_SPEAKER": "on", "VOICE_SPEAKER_MODEL": "none",   # its library is a stub; otherwise every fresh clone loads 25 MB
            "VOICE_KIDS_TOKEN": "kids-secret",
            "KISTE_CONFIG": str(self.tmp / "config"),
            "KISTE_LANGUAGE": "de", "KISTE_FIRMWARE_DIR": str(self.tmp / "no-firmware"), "KISTE_EXTENSIONS": str(self.tmp / "no-extensions"),
            **{k: v for k, v in os.environ.items() if k.startswith("COVERAGE_")}, **env}   # tests/coverage.sh counts what the server does
        self.log: list = []
        self.proc = None
        self._replies = 0
        self.start()

    # ---- the server process
    def start(self) -> None:
        self.out = (self.tmp / "server.log").open("a")
        self.proc = subprocess.Popen(
            [sys.executable, "-m", "uvicorn", APP, "--host", "127.0.0.1", "--port", str(self.port),
             "--timeout-graceful-shutdown", "1"],
            cwd=ROOT, env=self.env, stdout=self.out, stderr=subprocess.STDOUT, start_new_session=True)
        for _ in range(1500):
            try:
                if self.get("/health")[0] == 200:
                    return
            except OSError:
                pass
            if self.proc.poll() is not None:
                break
            time.sleep(0.02)
        raise RuntimeError("server did not start:\n" + self.server_log())

    def kill(self, sig=signal.SIGKILL) -> None:
        self.proc.send_signal(sig)
        self.proc.wait(20)
        self.out.close()

    def close(self) -> None:
        if self.proc.poll() is None:
            self.kill(signal.SIGTERM)
        self.pocket.server.shutdown()
        self.pocket.server.server_close()
        shutil.rmtree(self.tmp, ignore_errors=True)

    def __enter__(self):
        return self

    def __exit__(self, *_exc):
        self.close()

    def server_log(self) -> str:
        return (self.tmp / "server.log").read_text()

    # ---- HTTP
    def request(self, method: str, path: str, body: bytes | None = None, headers: dict | None = None):
        """(status, content type, parsed JSON or bytes)"""
        h = {"Authorization": f"Bearer {TOKEN}", **(headers or {})}
        url = path if path.startswith("http") else self.url + path
        req = urllib.request.Request(url, data=body, method=method, headers=h)
        try:
            r = urllib.request.urlopen(req, timeout=60)
        except urllib.error.HTTPError as e:
            r = e
        with r:
            data, ctype = r.read(), r.headers.get("content-type", "")
        return r.status, ctype, json.loads(data) if ctype.startswith("application/json") else data

    def get(self, path: str, **kw):
        return self.request("GET", path, **kw)

    # ---- what the user does
    def audio(self, says: str, pitch: float = OWNER, seconds: float = 2.0) -> bytes:
        wav = tone_wav(pitch, seconds)
        with wave.open(io.BytesIO(wav)) as w:
            pcm = w.readframes(w.getnframes())
        (self.ctl / "heard" / hashlib.sha256(pcm).hexdigest()).write_text(says)
        return wav

    def upload(self, wav: bytes, wait: float = 20, query: str = "", **fields):
        b = uuid.uuid4().hex
        body = b"".join(f'--{b}\r\nContent-Disposition: form-data; name="{k}"\r\n\r\n{v}\r\n'.encode()
                        for k, v in fields.items())
        body += (f'--{b}\r\nContent-Disposition: form-data; name="audio"; filename="a.wav"\r\n'
                 "Content-Type: audio/wav\r\n\r\n").encode() + wav + f"\r\n--{b}--\r\n".encode()
        return self.request("POST", f"/api/ask?wait={wait}{query}", body,
                            {"Content-Type": f"multipart/form-data; boundary={b}"})

    def ask(self, says: str, pitch: float = OWNER, seconds: float = 2.0, wait: float = 20, **fields) -> dict:
        """Speak to the box. Everything the box gets back lands in the log."""
        status, _ctype, job = self.upload(self.audio(says, pitch, seconds), wait, source="box", **fields)
        if wait:
            self.see(f"ask {says!r}", status, job)
        else:   # how far the job got by now is chance
            self.see(f"ask {says!r}", status, {k: job[k] for k in ("id", "who", "done", "source")})
        return job

    def say(self, text: str, wait: float = 20, query: str = "", **fields) -> dict:
        body = json.dumps({"text": text, **fields}).encode()
        status, _ctype, job = self.request("POST", f"/api/say?wait={wait}{query}", body,
                                           {"Content-Type": "application/json"})
        self.see(f"say {text!r}", status, job)
        return job

    def listen(self, job: dict, after: int = 0, fmt: str = "mp3") -> list[str]:
        """Fetch and "play" the answer part by part like the box; returns the texts."""
        texts = []
        while True:
            _s, _c, n = self.get(f"/api/jobs/{job['id']}/next?after={after}&wait=20")
            self.see(f"next after={after}", n)
            if n["ready"] != "yes":
                return texts
            status, ctype, sound = self.get(n["url"] + (f"?format={fmt}" if fmt else ""))
            self.see(f"part {n['part']}", status, ctype, len(sound) > 200)
            texts.append(n["text"])
            after = n["part"]
            if n["more"] != "yes":
                return texts

    def wait_status(self, job: dict, *states: str) -> dict:
        for _ in range(1000):
            j = self.get(f"/api/jobs/{job['id']}")[2]
            if j["status"] in states:
                return j
            time.sleep(0.02)
        raise AssertionError(f"job stays {j['status']}, expected {states}\n{self.server_log()[-3000:]}")

    # ---- what the agent does
    def reply(self, *steps) -> None:
        """Script the next agent run: strings are spoken, dicts see bin/fake-agent."""
        self._replies += 1
        steps = [{"say": s} if isinstance(s, str) else s for s in steps]
        tmp = self.ctl / "replies" / f"{self._replies:03}.tmp"
        tmp.write_text(json.dumps(steps))
        tmp.rename(tmp.with_suffix(".json"))

    def open_gate(self, name: str) -> None:
        (self.ctl / "gates" / name).touch()

    def notes(self, kind: str) -> list[dict]:
        f = self.ctl / f"{kind}.jsonl"
        return [json.loads(x) for x in f.read_text().splitlines(True) if x.endswith("\n")] if f.exists() else []   # the last one may still be half written

    def edit(self, name: str, **fields) -> None:
        """Turn back the clock: change fields of a JSON file in the data folder while the server runs."""
        f = self.data / name
        f.write_text(json.dumps({**json.loads(f.read_text()), **fields}))

    # ---- the record
    def see(self, what: str, *facts) -> None:
        self.log.append([what, *facts])

    def files(self) -> dict:
        """Data folder at the end: names of all files, contents where they matter."""
        out = {}
        for p in sorted(self.data.rglob("*"), key=lambda p: (p.stat().st_mtime_ns, str(p))):
            name = str(p.relative_to(self.data))
            if p.is_dir() or name.startswith("box-log/ping") or name == "speaker-profile.json":
                continue
            if p.name in ("state.json", "voices.json", "pending-cut.json", "usage.json", "box.json", "job.json"):
                out[name] = json.loads(p.read_text())
            elif p.suffix in (".jsonl", ".csv", ".log"):
                out[name] = p.read_text().splitlines()
            else:
                out[name] = "file"
        return out

    def record(self) -> dict:
        for _ in range(500):   # models load in the background after the start
            if len(self.notes("models")) >= 2:
                break
            time.sleep(0.02)
        ids: dict[str, str] = {}

        def text(s: str) -> str:
            s = UUID.sub(lambda m: ids.setdefault(m[0], f"<id{len(ids) + 1}>"), s)
            for path, name in ((self.ctl, "<ctl>"), (self.data, "<data>"), (self.brain, "<brain>"), (self.tmp, "<tmp>"),
                               (ROOT, "<root>")):
                s = s.replace(str(path), name)
            s = s.replace(self.url, "<server>")
            s = re.sub(r"kids-[0-9a-f]{12}\b", "kids-<n>", s)
            s = re.sub(r"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d(\+\d\d:\d\d)?", "<time>", s)
            s = re.sub(r"\b\d{4}-\d\d-\d\d\b", "<day>", s)
            s = re.sub(r"\b\d\d\.\d\d\.(?= )", "<date>", s)
            s = re.sub(r"\bVoice [A-Z][a-z]{2} \d\d,", "Voice <date>,", s)   # the same in English
            s = re.sub(r"\b\d\d:\d\d(:\d\d)?\b", "<clock>", s)
            s = re.sub(r"\bTZ=NOON[+-]\d+", "TZ=<noon>", s)
            if len(s) > 1000:   # long prompts: any change shows, but the record stays readable
                return f"{s[:60]} … sha256:{hashlib.sha256(s.encode()).hexdigest()}"
            return s

        def clean(v, key=""):
            if key == "timings" and isinstance(v, dict):
                return sorted(v)
            if key in VOLATILE and v:
                return "<volatile>"
            if isinstance(v, dict):
                return {text(str(k)): clean(x, k) for k, x in v.items()}
            if isinstance(v, (list, tuple)):
                return [clean(x) for x in v]
            if isinstance(v, bytes):
                return f"{len(v)} bytes"
            return text(v) if isinstance(v, str) else v

        return clean({"log": self.log, "agent": self.notes("agent"), "stt": self.notes("stt"), "tts": self.notes("tts"),
                      "models": sorted(self.notes("models"), key=str), "files": self.files()})
