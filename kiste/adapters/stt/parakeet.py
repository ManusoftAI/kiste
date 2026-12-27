"""NVIDIA Parakeet TDT 0.6B v3 on the CPU: 25 European languages, detects the language by itself. It takes no name hints,
words.py makes up for that.

The model fails above 400 s and its memory grows with the square of the length, so long recordings go in pieces.
It cannot be told the language: of one second of German ("Jo, was geht?") it sometimes makes Russian ("Я у вас кет.")."""
import logging
import threading
import unicodedata

import numpy as np

from kiste import words
from kiste.audio import pieces

log = logging.getLogger("kiste.parakeet")

MODEL = "nemo-parakeet-tdt-0.6b-v3"   # full precision: the int8 export returns empty text for German recordings
REPO = "istupakov/parakeet-tdt-0.6b-v3-onnx"
FILES = ("config.json", "vocab.txt", "decoder_joint-model.onnx", "encoder-model.onnx", "encoder-model.onnx.data")


OTHER_SCRIPTS = {"CYRILLIC": ("bg", "ru", "uk"), "GREEK": ("el",)}   # all other languages of the model write in Latin
SILENCE = np.zeros(16000, np.float32)


def wrong_script(text, language):
    """Letters that the language does not have."""
    scripts = [s for s, languages in OTHER_SCRIPTS.items() if language[:2] not in languages]
    return any(unicodedata.name(c, "").startswith(s) for c in text for s in scripts)


def download(folder):
    """Fetch what is missing. onnx_asr itself takes any existing folder for complete, also after a broken download.
    Files only get their final name when they are complete."""
    if not all((folder / name).is_file() for name in FILES):
        from huggingface_hub import snapshot_download
        snapshot_download(REPO, local_dir=folder, allow_patterns=list(FILES))


class Parakeet:
    def __init__(self, folder, known=tuple):
        self.folder, self.known = folder, known   # known(): words it should know
        self._chases = {}
        self._model = None
        self._lock = threading.Lock()

    def load(self):
        with self._lock:
            if self._model is None:
                import onnx_asr
                download(self.folder)
                self._model = onnx_asr.load_model(MODEL, path=self.folder)
            return self._model

    def _recognize(self, piece, language):
        model = self.load()
        text = self._with_words(model, piece)
        if wrong_script(text, language):
            # With a second of silence around it the model mostly gets it right. Not for every recording: in longer
            # ones it then leaves out a word now and then.
            text = model.recognize(np.concatenate([SILENCE, piece, SILENCE]), sample_rate=16000).strip() or text
        return text

    def _with_words(self, model, piece):
        if known := self.known():
            try:
                return words.hear(model.asr, piece, known, self._chases)
            except Exception:   # it uses the inside of onnx_asr, which another version may change
                log.exception("words.txt has no effect")
        return model.recognize(piece, sample_rate=16000).strip()

    def transcribe(self, audio, language):
        from faster_whisper.audio import decode_audio
        return " ".join(filter(None, (self._recognize(piece, language) for piece in pieces(decode_audio(str(audio))))))


def create(settings):
    return Parakeet(settings.models / "parakeet-tdt-0.6b-v3", words.WordList(settings.config / "words.txt"))
