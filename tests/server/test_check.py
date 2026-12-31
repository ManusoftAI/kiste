"""The command that tries out adapters. The examples in docs/extend.md are adapters as well: they have to pass."""
import re
import sys

import pytest

from conftest import ROOT, beep
from kiste import check

GUIDE = (ROOT / "docs/extend.md").read_text()


@pytest.fixture
def run(tmp_path, monkeypatch, capsys):
    monkeypatch.setenv("KISTE_EXTENSIONS", str(tmp_path / "extensions"))
    monkeypatch.setenv("KISTE_CONFIG", str(tmp_path / "none"))
    monkeypatch.chdir(tmp_path)

    def run(kind, code, *args, name="mine"):
        d = tmp_path / "extensions" / name
        d.mkdir(parents=True, exist_ok=True)
        (d / "adapter.py").write_text(code)
        for m in [m for m in sys.modules if m.startswith("kiste_extension_")]:
            del sys.modules[m]
        return check.main([kind, name, *args]), capsys.readouterr().out
    return run


def example(title):
    return re.search(rf"## {title}\n.*?```python\n(.*?)```", GUIDE, re.S)[1]


def test_example_brain_in_the_guide(run):
    assert run("brain", example("A language model"), "Hello")[0] == 0


def test_example_voice_in_the_guide(run, tmp_path, monkeypatch):
    monkeypatch.setattr("subprocess.run", lambda *_a, **_k: type("R", (), {"stdout": beep()}))
    assert run("tts", example("A voice"))[0] == 0 and (tmp_path / "check.wav").exists()


def test_example_ears_in_the_guide(run, tmp_path, monkeypatch):
    (tmp_path / "a.wav").write_bytes(beep())
    monkeypatch.setattr("subprocess.run", lambda *_a, **_k: type("R", (), {"stdout": " Hello \n"}))
    code, out = run("stt", example("Speech recognition"), "a.wav")
    assert code == 0 and "'Hello'" in out


BRAIN = """
from kiste.contracts import *
class B:
    capabilities = Capabilities()
    def ask(self, turn):
        {}
def create(settings): return B()
"""


@pytest.mark.parametrize("body,complaint", [
    ("yield Say('x')", "without Done"), ("yield Done()", "no Say"), ("yield 'x'", "expected Say"),
    ("yield Say('x'); yield Done('s')", "do not fit"), ("yield Say('x'); yield Done(); yield Say('y')", "after Done"),
    ("raise BrainError('limit', 'empty'); yield", "limit: empty")])
def test_mistakes_of_a_brain_are_named(run, body, complaint):
    code, out = run("brain", BRAIN.format(body))
    assert code == 1 and complaint in out


def test_voice_that_returns_no_wav(run):
    code, out = run("tts", "class V:\n    def speak(self, text): return b'x'\ndef create(s): return V()")
    assert code == 1 and "WAV" in out


def test_crash_and_missing_adapter_end_with_a_clear_line(run, capsys):
    code, out = run("tts", "class V:\n    def speak(self, text): return open('/no/voice').read()\ndef create(s): return V()")
    assert code == 1 and out.strip().splitlines()[-1].startswith("NOT OK: FileNotFoundError")
    assert check.main(["tts", "nobody"]) == 1 and "no tts adapter 'nobody'" in capsys.readouterr().out


@pytest.mark.parametrize("code", ["en", "de"])
def test_built_in_languages(code, capsys):
    assert check.main(["language", code]) == 0


def test_help(capsys):
    assert check.main([]) == 2 and "kiste.check brain" in capsys.readouterr().out


FORKS = """
from kiste.contracts import *
class B:
    capabilities = Capabilities(sessions=True, forks=True)
    def ask(self, turn):
        yield Say('Nine.')
        yield Done(session={})
    def usage(self, fresh): return {}
def create(settings): return B()
"""
SHAPE = "{'provider': 'mine', 'name': 'Mine', 'limits': ['5 h']}"


@pytest.mark.parametrize("session,usage,complaint", [
    ("'copy' if turn.fork else 's'", SHAPE, ""), ("'s'", SHAPE, "made no new session"), ("'copy' if turn.fork else 's'", "{'used': 3}", "usage() has another shape")])
def test_a_brain_that_forks_and_knows_its_quota(run, session, usage, complaint):
    code, out = run("brain", FORKS.format(session, usage))
    assert (code, complaint in out) == (int(bool(complaint)), True) and ("quota: ['5 h']" in out) == (not complaint)


def test_a_slow_voice_and_ears_are_loaded_first_and_it_is_said(run, tmp_path, monkeypatch):
    (tmp_path / "a.wav").write_bytes(beep())
    ears = "class E:\n    def load(self): self.text = 'Hello'\n    def transcribe(self, file, language): return self.text\ndef create(s): return E()"
    assert "'Hello'" in run("stt", ears, "a.wav")[1]
    clock = iter([0.0, 60.0])
    monkeypatch.setattr(check, "time", type("", (), {"monotonic": lambda: next(clock)}))   # only there: other threads look at the real one
    voice = "class V:\n    def load(self): self.file = 'a.wav'\n    def speak(self, text): return open(self.file, 'rb').read()\ndef create(s): return V()"
    code, out = run("tts", voice)
    assert code == 0 and "slower than speaking" in out
