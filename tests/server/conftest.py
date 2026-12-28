"""Server tests without network, models and real data. The server is built like the real one, but its brains, ears and
voice are fakes, handed in at the same place where the real adapters go."""
import os
import sys
import uuid
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
for _k in [k for k in os.environ if k.startswith(("VOICE_", "KISTE_"))]:
    del os.environ[_k]
sys.path.insert(0, str(ROOT))

import speaker  # noqa: E402
from kiste import registry  # noqa: E402
from kiste.contracts import Capabilities, Done, Say  # noqa: E402
from kiste.jobs import now_iso  # noqa: E402
from kiste.server import Server  # noqa: E402
from kiste.settings import Settings  # noqa: E402


class FakeBrain:
    def __init__(self, world, who, capabilities):
        self.world, self.who, self.capabilities, self.is_ready = world, who, capabilities, True

    def ready(self):
        return self.is_ready

    def ask(self, turn):
        said = " ".join(f"{q} {a}" for q, a in turn.history)
        self.world.turns.append(turn)
        self.world.calls.append((self.who, f"{said} {turn.text}".strip()))
        if self.world.gate:
            self.world.gate.wait(5)
        for t in self.world.answer:
            yield Say(t)
        if self.world.error:
            raise self.world.error
        yield Done("sitzung-1" if self.capabilities.sessions else None)


OWNER_BRAIN = Capabilities(sessions=True, tools=True)
KIDS_BRAIN = Capabilities(web=True, isolated=True)


class World:
    """Knobs and record of one test. `server` is the whole server, the shortcuts below are its parts."""

    def __init__(self, tmp_path, monkeypatch, brains=None, **env):
        self.voice, self.heard, self.error, self.gate = (0.8, 3.0), "Wie spät ist es?", None, None
        self.answer = ["Es ist drei Uhr."]
        self.calls, self.turns, self.spoken = [], [], []   # calls: (who, prompt)
        self.mute = ()   # texts the voice fails at
        world = self

        class Ears:
            def transcribe(self, _audio, _language):
                return world.heard

        class Mouth:
            def speak(self, text):
                world.spoken.append(text)
                if any(m in text for m in world.mute):
                    raise RuntimeError("Stimme streikt")
                return beep(0.3)
        fakes = {("brain", "claude-code"): FakeBrain(self, "owner", (brains or {}).get("owner") or OWNER_BRAIN),
                 ("brain", "claude-container"): FakeBrain(self, "kids", (brains or {}).get("kids") or KIDS_BRAIN),
                 ("stt", "parakeet"): Ears(), ("tts", "piper"): Mouth()}
        real = registry.load
        monkeypatch.setattr(registry, "load", lambda kind, name, s: registry.Adapter(kind, name, ROOT, fakes[kind, name])
                            if (kind, name) in fakes else real(kind, name, s))
        monkeypatch.setattr(speaker, "score_file", self.score)
        self.profile = tmp_path / "speaker-profile.json"
        self.profile.write_text("{}")
        monkeypatch.setattr(speaker, "PROFILE", self.profile)
        self.server = Server(Settings({"VOICE_DATA": str(tmp_path), "VOICE_TOKEN": "t", "VOICE_SPEAKER": "on", "VOICE_KIDS": "on",
                                       "KISTE_OWNER_NAME": "Alex", "KISTE_LANGUAGE": "de", **env},
                                      root=tmp_path))
        self.jobs, self.pipeline, self.box = self.server.jobs, self.server.pipeline, self.server.box
        self.owner, self.kids, self.lang = self.server.owner, self.server.kids, self.server.lang
        self.state = self.owner.memory
        self.jobs.folder.mkdir(exist_ok=True)   # there after a "restart" in the same folder

    def score(self, _path):
        if isinstance(self.voice, Exception):
            raise self.voice
        return self.voice

    def new_job(self, **fields):
        i = str(uuid.uuid4())
        self.jobs.save({"id": i, "status": "queued", "created": now_iso(), "source": "box", **fields})
        return i

    def ask(self, voice=None, **fields):
        """Send a recording through the pipeline, returns the finished job."""
        if voice is not None:
            self.voice = voice
        i = self.new_job(input="input.wav", **fields)
        (self.jobs.dir(i) / "input.wav").write_bytes(b"a")
        self.calls.clear()
        self.pipeline.process(i)
        return self.jobs.load(i)


def beep(secs=0.5, rate=24000, channels=1):
    import io
    import math
    import struct
    import wave
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(b"".join(struct.pack("<h", int(8000 * math.sin(i / 10))) * channels
                               for i in range(int(secs * rate))))
    return buf.getvalue()


@pytest.fixture
def world(tmp_path, monkeypatch):
    """Factory, for tests that need other settings."""
    return lambda **env: World(tmp_path, monkeypatch, **env)


@pytest.fixture
def w(world):
    return world()
