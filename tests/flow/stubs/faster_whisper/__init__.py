from types import SimpleNamespace

import flowstub

from .audio import decode_audio


class WhisperModel:
    def __init__(self, model, **kw):
        flowstub.note("models", lib="whisper", model=model, device=kw.get("device"))

    def transcribe(self, path, **kw):
        flowstub.note("stt", lib="whisper", **kw)
        words = flowstub.heard(decode_audio(path))
        return ([SimpleNamespace(text=" " + words)] if words else []), None
