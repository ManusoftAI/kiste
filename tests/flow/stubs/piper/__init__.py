from pathlib import Path

import flowstub


class PiperVoice:
    @classmethod
    def load(cls, path, **_kw):
        flowstub.note("models", lib="piper", model=Path(path).name)
        return cls()

    def synthesize_wav(self, text, w, **_kw):
        flowstub.note("tts", lib="piper", text=text)
        flowstub.tone(w, text)
