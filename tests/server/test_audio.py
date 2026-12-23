"""Sound: converting, making the parts of an answer, formats for the box. Real encoders, only the voice is a beep."""
import io
import threading
import wave

import numpy as np
import pytest

from conftest import beep
from kiste.lexicon import Lexicon
from kiste import audio
from kiste.adapters.tts import pocket
from kiste.api import box_format
from kiste.lang import de
from kiste.speech import Reader, Voice


def seconds(path):
    import av
    with av.open(str(path)) as c:
        s = c.streams.audio[0]
        return sum(f.samples for f in c.decode(s)) / s.rate


@pytest.fixture
def wav(tmp_path):
    p = tmp_path / "part1.wav"
    p.write_bytes(beep())
    return p


def test_m4a_joins_parts(wav, tmp_path):
    out = tmp_path / "answer.m4a"
    audio.wav_to_m4a([wav, wav], out)
    assert seconds(out) == pytest.approx(1.0, abs=0.15)
    assert not list(tmp_path.glob("*.tmp*"))


def test_mp3_is_small_and_cached(wav, tmp_path):
    out = audio.wav_to_mp3(wav, tmp_path / "part1.mp3")
    assert out.stat().st_size < wav.stat().st_size / 5 and seconds(out) == pytest.approx(0.5, abs=0.15)
    before = out.stat().st_mtime_ns
    audio.wav_to_mp3(wav, out)
    assert out.stat().st_mtime_ns == before


def test_mp3_requested_twice_at_once(wav, tmp_path):
    """The box breaks off and asks again at once: both requests encode the same file."""
    errors = []

    def go():
        try:
            audio.wav_to_mp3(wav, tmp_path / "part1.mp3")
        except Exception as e:
            errors.append(e)
    ts = [threading.Thread(target=go) for _ in range(6)]
    [t.start() for t in ts]
    [t.join() for t in ts]
    assert not errors and seconds(tmp_path / "part1.mp3") == pytest.approx(0.5, abs=0.15)
    assert not list(tmp_path.glob("*.tmp*"))


def test_box_formats(wav):
    assert box_format(wav.with_suffix(".m4a"), "wav").media_type == "audio/wav"
    assert box_format(wav.with_suffix(".m4a"), "mp3").media_type == "audio/mpeg"
    assert box_format(wav.with_suffix(".m4a"), "") is None
    assert box_format(wav.with_name("fehlt.m4a"), "mp3") is None


def test_pitch_keeps_length():
    out = audio.pitch_wav(beep(1.0), 0.9)
    with wave.open(io.BytesIO(out)) as w:
        assert w.getframerate() == 24000 and w.getnframes() / 24000 == pytest.approx(1.0, abs=0.1)
    stereo = beep(0.1, channels=2)
    assert audio.pitch_wav(stereo, 0.9) == stereo, "an unknown format stays as it is"


class Mouth:
    def __init__(self, broken=False):
        self.broken, self.said = broken, []

    def speak(self, text):
        self.said.append(text)
        if self.broken:
            raise OSError("Dienst aus")
        return beep(0.3)


def test_falls_back_to_the_second_voice(tmp_path):
    first, second = Mouth(broken=True), Mouth()
    out = Voice(first, de, fallback=second).wav("x", tmp_path / "a.wav")
    assert out.read_bytes() == beep(0.3) and first.said == second.said == ["x"]


def test_failure_without_fallback_is_an_error(tmp_path):
    with pytest.raises(OSError):
        Voice(Mouth(broken=True), de).wav("x", tmp_path / "a.wav")


def test_synthesize_keeps_wav_if_encoding_fails(tmp_path, monkeypatch):
    def broken(_srcs, _dst):
        raise RuntimeError("no encoder")
    monkeypatch.setattr(audio, "wav_to_m4a", broken)
    assert Voice(Mouth(), de).synthesize("Hallo", tmp_path / "answer.m4a").suffix == ".wav"


class Reply(io.BytesIO):
    pass


@pytest.mark.parametrize("data,ok", [(beep(0.1), True), (beep(0.1)[:-1], True), (b"<html>Fehler</html>", False),
                                     (beep(0)[:44], False), (b"", False)])
def test_pocket_answer(monkeypatch, data, ok):
    import urllib.request
    monkeypatch.setattr(urllib.request, "urlopen", lambda *_a, **_k: Reply(data))
    voice = pocket.Pocket("http://x", "azelma")
    if ok:
        with wave.open(io.BytesIO(voice.speak("Hallo"))) as w:
            assert w.getframerate() == 24000 and w.getnframes() >= 2399
    else:
        with pytest.raises(Exception):
            voice.speak("Hallo")


def test_numbers_and_pronunciation_reach_the_voice(tmp_path):
    mouth = Mouth()
    Voice(mouth, de, Lexicon(de.PRONUNCIATION)).wav("Die PV liefert 5 kW.", tmp_path / "a.wav")
    assert mouth.said == ["Die Pe Vau liefert fünf Kilowatt."]


# ---- answer in parts while the model is still writing

def reader(w):
    i = w.new_job(status="thinking")
    return i, Reader(w.jobs, w.server.voice, i)


def test_reader_makes_parts_and_whole_answer(w):
    i, r = reader(w)
    r.say("**Erstens** kommt dieser etwas längere Satz. Zweitens noch einer.")
    r.say("  ")
    r.say("Und Schluss.")
    out = r.finish()
    j = w.jobs.load(i)
    assert j["part_texts"] == ["Erstens kommt dieser etwas längere Satz.", "Zweitens noch einer.", "Und Schluss."]
    assert j["parts"] == ["part1.m4a", "part2.m4a", "part3.m4a"]
    assert all((w.jobs.dir(i) / p).exists() for p in j["parts"]) and seconds(out) == pytest.approx(0.9, abs=0.2)


def test_reader_one_broken_part_keeps_the_rest(w):
    w.mute = ("kaputt",)
    i, r = reader(w)
    r.say("Das ist der erste ganze Satz hier. Der zweite ist leider kaputt. Der dritte klappt wieder.")
    r.say("Ende.")
    out = r.finish()
    texts = w.jobs.load(i)["part_texts"]
    assert texts[0] == "Das ist der erste ganze Satz hier." and texts[-1] == "Ende."
    assert seconds(out) == pytest.approx(0.3 * len(texts), abs=0.2), "nothing twice in the complete file"


def test_reader_nothing_said(w):
    assert reader(w)[1].finish() is None


def test_long_recordings_are_cut_in_pauses():
    rate = 16000
    speech = np.sin(np.arange(int(9.5 * rate)) / 5).astype(np.float32)
    pause = np.zeros(rate // 2, np.float32)
    x = np.concatenate([speech, pause] * 15)   # 150 s
    found = audio.pieces(x)
    assert np.array_equal(np.concatenate(found), x), "nothing is lost or heard twice"
    assert len(found) == 3 and all(len(p) <= 60 * rate for p in found)
    for p in found[:-1]:
        assert not np.abs(p[-1000:]).any(), "cut in a pause"


@pytest.mark.parametrize("n", [0, 1, 16000, 60 * 16000])
def test_short_recordings_stay_whole(n):
    x = np.ones(n, np.float32)
    assert [len(p) for p in audio.pieces(x)] == [n]


def test_without_a_pause_pieces_are_still_short_enough():
    found = audio.pieces(np.ones(601 * 16000, np.float32))
    assert max(map(len, found)) <= 60 * 16000 and sum(map(len, found)) == 601 * 16000


def test_m4a_joins_parts_of_different_voices(wav, tmp_path):
    """Pocket speaks with 24 kHz. If it failed in between and Piper took over, the finished answer ended as an error."""
    other = tmp_path / "part2.wav"
    with wave.open(str(other), "wb") as w:
        w.setnchannels(1), w.setsampwidth(2), w.setframerate(22050)
        w.writeframes(bytes(2 * 22050))
    audio.wav_to_m4a([wav, other, wav], tmp_path / "answer.m4a")
    assert seconds(tmp_path / "answer.m4a") == pytest.approx(2.0, abs=0.15)
