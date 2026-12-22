"""faster-whisper on the CPU. [whisper] model picks the size, hints lists names it should know."""
import threading


class Whisper:
    def __init__(self, model, hints, folder):
        self.name, self.hints, self.folder = model, hints, folder
        self._model = None
        self._lock = threading.Lock()

    def load(self):
        with self._lock:
            if self._model is None:
                from faster_whisper import WhisperModel
                self._model = WhisperModel(self.name, device="cpu", compute_type="int8", download_root=str(self.folder))
            return self._model

    def transcribe(self, audio, language):
        segments, _info = self.load().transcribe(str(audio), language=language, beam_size=1, vad_filter=True,
                                                 initial_prompt=self.hints)
        return " ".join(s.text.strip() for s in segments).strip()


def create(settings):
    return Whisper(settings.str("whisper.model", "small"),
                   settings.str("whisper.hints") or None, settings.models / "whisper")
