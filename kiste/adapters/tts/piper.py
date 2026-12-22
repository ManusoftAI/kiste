"""Piper: small, very fast, runs everywhere. [piper] voice is the path of a voice (.onnx)."""
import io
import threading
import wave
from collections import defaultdict

DEFAULT = defaultdict(lambda: "en_US-lessac-medium.onnx", de="de_DE-thorsten-medium.onnx")


class Piper:
    def __init__(self, voice):
        self.voice = voice
        self._model = None
        self._lock = threading.Lock()

    def load(self):
        with self._lock:
            if self._model is None:
                from piper import PiperVoice
                self._model = PiperVoice.load(self.voice)
            return self._model

    def speak(self, text):
        buf = io.BytesIO()
        with wave.open(buf, "wb") as w:
            self.load().synthesize_wav(text, w)
        return buf.getvalue()


def create(settings):
    return Piper(str(settings.path("piper.voice", settings.models / "piper" / DEFAULT[settings.str("language", "en")[:2]])))
