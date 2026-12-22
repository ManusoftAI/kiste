"""Kyutai Pocket TTS as a service of its own (kiste/service.py starts it): POST /tts with `text` and `voice_url`.

[pocket] url is its address, voice a built-in voice name or URL (empty = the service's default)."""
import io
import urllib.parse
import urllib.request
import wave


class Pocket:
    def __init__(self, url, voice):
        self.url, self.voice = url, voice

    def speak(self, text):
        fields = {"text": text, **({"voice_url": self.voice} if self.voice else {})}
        req = urllib.request.Request(self.url + "/tts", data=urllib.parse.urlencode(fields).encode())
        with urllib.request.urlopen(req, timeout=120) as r:
            data = r.read()
        # The answer is streamed: a 16-bit mono WAV whose header has a placeholder length, so keep only the samples
        if data[:4] != b"RIFF" or data[36:40] != b"data":
            raise RuntimeError(f"unexpected pocket-tts answer: {data[:64]!r}")
        pcm = data[44:]
        if len(pcm) < 2:
            raise RuntimeError("pocket-tts returned no audio")
        buf = io.BytesIO()
        with wave.open(buf, "wb") as w:
            w.setnchannels(int.from_bytes(data[22:24], "little"))
            w.setsampwidth(2)
            w.setframerate(int.from_bytes(data[24:28], "little"))
            w.writeframes(pcm[:len(pcm) // 2 * 2])
        return buf.getvalue()


def create(settings):
    return Pocket(settings.str("pocket.url", "http://127.0.0.1:10042"), settings.str("pocket.voice"))
