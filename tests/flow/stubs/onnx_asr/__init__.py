import flowstub


class _Model:
    def recognize(self, samples, sample_rate):
        flowstub.note("stt", lib="parakeet", sample_rate=sample_rate)
        return flowstub.heard(samples)


def load_model(name, path=None, **_kw):
    flowstub.note("models", lib="parakeet", model=name)
    return _Model()
