"""Adapters are found by name, your own ones first."""
import pytest

from kiste import registry
from kiste.contracts import Brain, SpeechToText, TextToSpeech
from kiste.settings import Settings


@pytest.fixture
def settings(tmp_path):
    return Settings({"VOICE_DATA": str(tmp_path), "KISTE_EXTENSIONS": str(tmp_path / "ext"), "KISTE_MY_EARS_WORD": "Hallo"})


def write(settings, name, code):
    d = settings.extensions / name
    d.mkdir(parents=True)
    (d / "adapter.py").write_text(code)
    return d


@pytest.mark.parametrize("kind,shape", [("brain", Brain), ("stt", SpeechToText), ("tts", TextToSpeech)])
def test_every_builtin_adapter_loads_and_fits(settings, kind, shape):
    names = registry.available(kind, settings)
    assert names
    for name in names:
        assert isinstance(registry.load(kind, name, settings).instance, shape)


def test_own_adapter_with_a_file_of_its_own(settings):
    d = write(settings, "my-ears", "from .helper import Ears\n\ndef create(settings):\n    return Ears(settings.str('my_ears.word'))\n")
    (d / "helper.py").write_text("class Ears:\n    def __init__(self, word):\n        self.word = word\n\n"
                                 "    def transcribe(self, audio, language):\n        return self.word\n")
    assert "my-ears" in registry.available("stt", settings)
    assert registry.load("stt", "my-ears", settings).instance.transcribe(None, "de") == "Hallo"


def test_own_adapter_replaces_a_builtin_one(settings):
    write(settings, "piper", "class P:\n    def speak(self, text):\n        return b''\n\ndef create(_s):\n    return P()\n")
    assert registry.load("tts", "piper", settings).path.parent.name == "piper"


@pytest.mark.parametrize("name", ["../secret", "", "A B"])
def test_bad_names(settings, name):
    with pytest.raises(ValueError, match="bad adapter name"):
        registry.load("tts", name, settings)


def test_helpful_errors(settings):
    with pytest.raises(ValueError, match="claude-code"):
        registry.load("brain", "gibtsnicht", settings)
    write(settings, "wrong", "def create(_s):\n    return object()\n")
    with pytest.raises(TypeError, match="contracts.py"):
        registry.load("brain", "wrong", settings)
