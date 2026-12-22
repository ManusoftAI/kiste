"""The voice print is the pitch: a tone of f Hz has similarity f/1000 with the profile [1, 0]."""
import numpy as np


class SpeakerEmbeddingExtractorConfig:
    def __init__(self, **_kw):
        pass


class _Stream:
    def accept_waveform(self, _rate, samples):
        self.samples = np.asarray(samples)

    def input_finished(self):
        pass


class SpeakerEmbeddingExtractor:
    def __init__(self, _cfg):
        pass

    def create_stream(self):
        return _Stream()

    def compute(self, s):
        spectrum = np.abs(np.fft.rfft(s.samples))
        score = min(1.0, float(np.argmax(spectrum)) * 16000 / len(s.samples) / 1000)
        return [score, (1 - score ** 2) ** 0.5]
