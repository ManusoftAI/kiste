"""Comparing voices without a model: cutting, averaging, learning, scoring."""
import hashlib
import io
import json
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from types import SimpleNamespace

import numpy as np
import pytest

import speaker

RATE = 16000
REAL_SCORE = speaker.score_file


def tone(secs, level=0.5):
    return (level * np.sin(np.arange(int(secs * RATE)) / 5)).astype(np.float32)


def unit(*v):
    v = np.array(v, dtype=np.float32)
    return v / np.linalg.norm(v)


@pytest.fixture
def lab(tmp_path, monkeypatch):
    """audio: file name -> samples; voices: file name -> voiceprint."""
    class Lab:
        audio, voices, last = {}, {}, None
    monkeypatch.setattr(speaker, "PROFILE", tmp_path / "profil.json")

    def load(path):
        Lab.last = path.parent.name
        return Lab.audio.get(path.parent.name, tone(2))
    monkeypatch.setattr(speaker, "load_audio", load)
    monkeypatch.setattr(speaker, "embed", lambda _s: Lab.voices[Lab.last])
    Lab.audio, Lab.voices = {}, {}

    def add(name, voice, source="box"):
        d = tmp_path / name
        d.mkdir()
        (d / "job.json").write_text(json.dumps({"source": source}))
        Lab.voices[name] = voice
        return d / "input.wav"
    Lab.add = staticmethod(add)
    return Lab


def test_trim_silence():
    s = np.concatenate([tone(1), np.zeros(RATE * 3, np.float32), tone(1)])
    assert len(speaker.trim_silence(s)) == pytest.approx(2 * RATE, abs=800)
    silent = np.zeros(RATE, np.float32)
    assert len(speaker.trim_silence(silent)) == RATE and len(speaker.trim_silence(silent[:10])) == 10


@pytest.mark.parametrize("samples,secs", [(np.zeros(0, np.float32), 0), (tone(0.4), 0.4)])
def test_too_short_is_not_judged(lab, samples, secs):
    p = lab.add("a", unit(1, 0))
    lab.audio["a"] = samples
    v, got = speaker.embed_file(p)
    assert v is None and got == pytest.approx(secs, abs=0.05)


def test_quiet_recording_counts_like_a_loud_one(lab):
    p = lab.add("a", unit(1, 0))
    lab.audio["a"] = tone(2, 0.003)
    assert speaker.embed_file(p)[0] is not None


def test_enroll_and_score(lab):
    own = [lab.add(f"m{i}", unit(1, 0.05 * i, 0)) for i in range(5)]
    phone = [lab.add(f"p{i}", unit(1, 0, 0.3), "iphone") for i in range(3)]
    kid = lab.add("kind", unit(-0.2, 1, 0))
    few = lab.add("sonst", unit(0, 0, 1), "web")
    synthetic = lab.add("test", unit(0, 0, 1), "test")
    prof = speaker.enroll(own + phone + [kid, few, synthetic])
    assert set(prof["profiles"]) == {"box", "iphone"}
    assert [d[0] for d in prof["info"]["box"]["dropped"]] == [str(kid)], "another voice is thrown out"
    assert REAL_SCORE(own[0])[0] > 0.9 and REAL_SCORE(kid)[0] < 0.4
    assert REAL_SCORE(phone[0])[0] > 0.95, "the profile that fits the device counts"


def test_no_profile(lab):
    assert REAL_SCORE(lab.add("a", unit(1, 0))) == (None, 0.0)


def test_enroll_needs_recordings(lab):
    with pytest.raises(SystemExit):
        speaker.enroll([lab.add("a", unit(1, 0))])
    assert not speaker.PROFILE.exists()


def test_enroll_skips_broken_files(lab, monkeypatch):
    files = [lab.add(f"m{i}", unit(1, 0)) for i in range(3)] + [lab.add("x", None)]
    (files[-1].parent / "job.json").write_text("{")
    assert speaker.enroll(files)["info"]["box"]["samples"] == 3


def test_voiceprint_of_a_long_recording_stays_quick(lab, monkeypatch):
    """The box waits for it while uploading."""
    seen = []
    monkeypatch.setattr(speaker, "embed", lambda s: seen.append(len(s)) or unit(1, 0))
    p = lab.add("a", unit(1, 0))
    lab.audio["a"] = tone(480)
    assert speaker.embed_file(p)[1] == pytest.approx(480, abs=1), "the real length is reported"
    assert seen == [speaker.MAX_SECONDS * RATE]


def test_model_is_fetched_once_and_checked(tmp_path, monkeypatch):
    monkeypatch.setattr(speaker, "MODEL", str(tmp_path / "speaker/m.onnx"))
    monkeypatch.setattr(speaker.urllib.request, "urlopen", lambda *_a, **_k: io.BytesIO(b"model"))
    with pytest.raises(RuntimeError, match="not the expected"):
        speaker.download()
    assert not (tmp_path / "speaker").exists()
    monkeypatch.setattr(speaker, "MODEL_SHA256", hashlib.sha256(b"model").hexdigest())
    speaker.download()
    monkeypatch.setattr(speaker.urllib.request, "urlopen", None)
    speaker.download()
    assert [f.name for f in (tmp_path / "speaker").iterdir()] == ["m.onnx"]


def test_two_who_need_the_model_at_the_same_time(tmp_path, monkeypatch):
    """After the first start the server loads it, and the first question needs it too. One got an error: voice not recognised."""
    fetched = []

    def slow(*_a, **_k):
        fetched.append(1)
        time.sleep(0.2)
        return io.BytesIO(b"model")
    monkeypatch.setattr(speaker, "MODEL", str(tmp_path / "m.onnx"))
    monkeypatch.setattr(speaker, "MODEL_SHA256", hashlib.sha256(b"model").hexdigest())
    monkeypatch.setattr(speaker.urllib.request, "urlopen", slow)
    monkeypatch.setattr(speaker, "_extractor", None)
    monkeypatch.setitem(sys.modules, "sherpa_onnx", SimpleNamespace(
        SpeakerEmbeddingExtractorConfig=lambda **_k: None, SpeakerEmbeddingExtractor=lambda _c: object()))
    with ThreadPoolExecutor(2) as pool:
        a, b = [f.result() for f in [pool.submit(speaker.extractor) for _ in range(2)]]
    assert a is b and len(fetched) == 1 and [f.name for f in tmp_path.iterdir()] == ["m.onnx"]


def test_the_server_never_sees_half_a_profile(lab, monkeypatch):
    """It reads the profile for every question, also while it is learned again."""
    files = [lab.add(f"m{i}", unit(1, 0)) for i in range(3)]
    speaker.enroll(files)
    before = speaker.PROFILE.read_text()

    def full_disk(self, text):
        self.write_bytes(text.encode()[:20])
        raise OSError("no space left")
    with monkeypatch.context() as m, pytest.raises(OSError):
        m.setattr(type(speaker.PROFILE), "write_text", full_disk)
        speaker.enroll(files)
    assert speaker.PROFILE.read_text() == before and REAL_SCORE(files[0])[0] > 0.9


def test_enroll_leaves_out_who_was_refused(lab, monkeypatch, tmp_path):
    """Refused recordings stay until the kids mode is ready. Enough of them, and the profile moved towards the other voice."""
    monkeypatch.setattr(speaker, "DATA", tmp_path)
    for name, job in {"new": {}, "me": {"who": "owner", "speaker": {"ok": True}}, "short": {"who": "short", "speaker": {"ok": True}},
                      "guest": {"who": "reject", "speaker": {"ok": False}}, "kid": {"who": "kids"},
                      "log": {"who": "owner", "speaker": {"ok": False}}, "broken": None}.items():
        d = tmp_path / "jobs" / name
        d.mkdir(parents=True)
        (d / "input.wav").touch()
        (d / "job.json").write_text("{" if job is None else json.dumps(job))
    assert [p.parent.name for p in speaker.own_recordings()] == ["me", "new", "short"]
