"""faster-whisper on the CPU. [whisper] model picks the size, hints lists names it should know, otherwise config/words.txt does."""
import threading

from kiste.words import WordList


class Whisper:
    def __init__(self, model, hints, folder, known=tuple):
        self.name, self.hints, self.folder, self.known = model, hints, folder, known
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
                                                 initial_prompt=self.hints or ", ".join(self.known()) or None)
        return " ".join(s.text.strip() for s in segments).strip()


def create(settings):
    return Whisper(settings.str("whisper.model", "small"),
                   settings.str("whisper.hints") or None, settings.models / "whisper", WordList(settings.config / "words.txt"))
