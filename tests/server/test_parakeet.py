import huggingface_hub
import numpy as np
import pytest

from kiste.adapters.stt import parakeet


@pytest.mark.parametrize("missing", [parakeet.FILES, parakeet.FILES[2:], parakeet.FILES[-1:], ()])
def test_missing_files_are_fetched_after_a_broken_download(tmp_path, monkeypatch, missing):
    """The installation on a Mac was interrupted, after that the half-filled folder counted as complete."""
    calls = []
    monkeypatch.setattr(huggingface_hub, "snapshot_download", lambda repo, **k: calls.append(k["local_dir"]))
    for name in set(parakeet.FILES) - set(missing):
        (tmp_path / name).touch()
    parakeet.download(tmp_path)
    assert calls == ([tmp_path] if missing else [])


def test_ten_minutes_reach_the_model_in_pieces(tmp_path, monkeypatch):
    """The model itself fails above 400 s."""
    from faster_whisper import audio
    seen = []

    class Model:
        def recognize(self, samples, sample_rate):
            seen.append(len(samples) / sample_rate)
            return "" if len(seen) == 2 else f" part {len(seen)} "
    monkeypatch.setattr(audio, "decode_audio", lambda _file: np.zeros(600 * 16000, np.float32))
    ears = parakeet.Parakeet(tmp_path)
    ears._model = Model()
    text = ears.transcribe(tmp_path / "input.wav", "en")
    assert max(seen) <= 60 and sum(seen) == 600
    assert text.startswith("part 1 part 3 part 4") and "  " not in text


@pytest.mark.parametrize("language,first,second,expected,calls", [
    ("de", "Я у вас кет.", "Jo, was geht?", "Jo, was geht?", 2),          # both are real, 2026-12-22
    ("de", "Äh, Йo, was geht?", "Äh, jo, was geht?", "Äh, jo, was geht?", 2),
    ("en", "Γεια", "Yeah", "Yeah", 2),
    ("de", "Я у вас кет.", "", "Я у вас кет.", 2),                          # better than nothing: the brain can guess
    ("de", "Was kostet das, 5 € für 3 µm?", "x", "Was kostet das, 5 € für 3 µm?", 1),
    ("ru", "Я у вас.", "x", "Я у вас.", 1), ("el", "Γεια", "x", "Γεια", 1), ("pl", "Zażółć gęślą", "x", "Zażółć gęślą", 1)])
def test_wrong_script_gets_a_second_try(tmp_path, monkeypatch, language, first, second, expected, calls):
    from faster_whisper import audio
    seen = []

    class Model:
        def recognize(self, samples, sample_rate):
            seen.append(len(samples))
            return first if len(seen) == 1 else second
    monkeypatch.setattr(audio, "decode_audio", lambda _file: np.ones(16000, np.float32))
    ears = parakeet.Parakeet(tmp_path)
    ears._model = Model()
    assert ears.transcribe(tmp_path / "input.wav", language) == expected
    assert seen == [16000, 48000][:calls], "the second time with silence around it"
