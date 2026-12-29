"""kiste ask "What time is it?": asks the server on this computer like a box would, shows and plays the answer."""
from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path

from .settings import WINDOWS, Settings

_direct = urllib.request.build_opener(urllib.request.ProxyHandler({}))   # never through the proxy of a company


class Client:
    def __init__(self, settings: Settings):
        self.url = f"http://127.0.0.1:{settings.int('port', 10041)}"
        self._head = {"Authorization": f"Bearer {settings.str('token')}"}

    def get(self, path: str, timeout: float = 60, form: dict | None = None) -> bytes:
        data = urllib.parse.urlencode(form).encode() if form else None
        with _direct.open(urllib.request.Request(self.url + path, data, self._head), timeout=timeout) as r:
            return r.read()

    def healthy(self) -> bool:
        try:
            return json.loads(self.get("/health", 3))["ok"]
        except (OSError, ValueError, KeyError):
            return False

    def accepted(self) -> bool:
        """Whether the server that answers here is the one with our token."""
        try:
            self.get("/api/jobs?limit=1", 10)
        except urllib.error.HTTPError as e:
            return e.code != 401
        return True

    def version(self) -> str | None:
        """What the running server is. None: it does not run, has another token, or is too old to say it."""
        try:
            return json.loads(self.get("/api/version", 5))["version"]
        except (OSError, ValueError, KeyError):
            return None

    def wait_healthy(self, seconds: float) -> bool:
        end = time.monotonic() + seconds
        while not (ok := self.healthy()) and time.monotonic() < end:
            time.sleep(1)
        return ok

    def ask(self, text: str, seconds: float = 600) -> dict:
        """The finished job, with `answer` or `error`."""
        job = json.loads(self.get("/api/ask?wait=50", form={"text": text}))
        end = time.monotonic() + seconds
        while job["status"] not in ("done", "error") and time.monotonic() < end:
            job = json.loads(self.get(f"/api/jobs/{job['id']}?wait=50"))
        return job

    def play(self, job: dict) -> None:
        if WINDOWS and job["status"] == "done":
            import winsound
            from .audio import m4a_to_wav
            with tempfile.TemporaryDirectory() as d:
                (source := Path(d) / "answer.m4a").write_bytes(self.get(f"/api/jobs/{job['id']}/audio"))
                m4a_to_wav(source, sound := Path(d) / "answer.wav")
                try:
                    winsound.PlaySound(str(sound), winsound.SND_FILENAME)
                except RuntimeError:   # no loudspeaker, the text is there
                    pass
            return
        player = next(filter(None, map(shutil.which, ("afplay", "ffplay"))), None)
        if not player or job["status"] != "done":
            return
        with tempfile.TemporaryDirectory() as d:
            file = Path(d) / "answer.m4a"
            file.write_bytes(self.get(f"/api/jobs/{job['id']}/audio"))
            subprocess.run([player, *(["-nodisp", "-autoexit", "-loglevel", "quiet"] if player.endswith("ffplay") else []), str(file)])


def main(args: list[str]) -> int:
    if not args:
        print(__doc__)
        return 2
    client = Client(Settings(os.environ))
    try:
        job = client.ask(" ".join(args))
    except urllib.error.HTTPError as e:
        print("The token in .env is not the one of the running server" if e.code == 401 else e, file=sys.stderr)
        return 1
    except OSError:
        print("The server does not run: kiste doctor", file=sys.stderr)
        return 1
    print(job.get("answer") or job.get("error") or "No answer")
    client.play(job)
    return 0 if job["status"] == "done" else 1
