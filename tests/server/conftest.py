"""Server tests without network, models and real data. The server is built like the real one, but its brains, ears and
voice are fakes, handed in at the same place where the real adapters go."""
import os
import shutil
import sys
import uuid
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
for _k in [k for k in os.environ if k.startswith(("VOICE_", "KISTE_"))]:
    del os.environ[_k]
os.environ |= {"LC_ALL": "C.UTF-8", "LANG": "C.UTF-8"}   # kiste setup asks in the language of the computer
sys.path.insert(0, str(ROOT))

import speaker  # noqa: E402
from kiste import registry, terminal  # noqa: E402
from kiste.contracts import Capabilities, Done, Say  # noqa: E402
from kiste.jobs import now_iso  # noqa: E402
from kiste.server import Server  # noqa: E402
from kiste.settings import Settings  # noqa: E402


# What only works with a shell, a pseudo terminal or the rights of files. For Windows there is test_windows.py
SHELL = {"test_app.py", "test_terminal.py", "test_usb.py", "test_run_claude_reads_stream", "test_run_claude_timeout",
         "test_run_claude_crash_keeps_reason", "test_claude_code_waits_for_the_text", "test_claude_code_is_not_left_running",
         "test_claude_gets_messages_while_it_works", "test_claude_answers_what_came_at_the_last_moment", "test_claude_time_starts_again",
         "test_vanished_session_takes_nothing_in", "test_timeout_kills_tools_too", "test_failure_while_speaking_stops_claude",
         "test_vanished_session_as_claude_reports_it", "test_open_in_terminal_on_a_mac", "test_shortcut_with_token", "test_voice_resume",
         "test_installer_through_a_pipe", "test_a_broken_download_does_nothing", "test_installer_says_why_not", "test_installer_leaves_other_folders_alone",
         "test_launchd", "test_systemd", "test_serve_in_a_window_brings_the_voice", "test_an_agent_is_installed_and_logged_in", "test_logged_in",
         "test_the_new_program_takes_the_place_of_the_old_one", "test_codex_answers_and_works", "test_codex_goes_on",
         "test_old_codex_cannot_copy_a_session", "test_codex_fails", "test_a_new_agent_is_one_file", "test_a_wrong_folder_is_asked_again_at_once",
         "test_serve", "test_restart_replaces_the_program", "test_who_has_it_open_cannot_always_be_found_out", "test_how_others_reach_this_computer",
         "test_the_firewall_is_only_a_matter_of_windows", "test_who_listens", "test_the_natural_voice_is_downloaded",
         "test_a_command_of_somebody_else_stays", "test_programs_and_folders", "test_an_agent_that_cannot_be_installed",
         "test_autostart_of_this_system", "test_uninstall_takes_the_command_with_it", "test_finding_the_box"}
if os.name == "nt":
    collect_ignore = sorted(x for x in SHELL if x.endswith(".py"))


@pytest.fixture(autouse=True)
def in_english():
    """Whoever has set something up in German must not leave that to the next test."""
    yield
    terminal.speak("en")


def pytest_collection_modifyitems(items):
    for item in items:
        if item.name.startswith(("test_update_", "test_which_version")) and not shutil.which("git"):
            item.add_marker(pytest.mark.skip(reason="needs git"))
        if os.name == "nt" and getattr(item, "originalname", item.name) in SHELL:
            item.add_marker(pytest.mark.skip(reason="not on Windows"))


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
