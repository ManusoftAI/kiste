"""config/words.txt: the list itself, and the second search for Parakeet with a small model made of a table."""
import logging
import os
from types import SimpleNamespace

import numpy as np
import pytest

from kiste import words
from kiste.adapters.stt import parakeet, whisper
from kiste.settings import ROOT, Settings

VOCABULARY = dict(enumerate([" K", "iste", " Kis", "te", " die", " Test", ",", " ja", "n", "<blk>"]))
IDS = {text: i for i, text in VOCABULARY.items()}


class Joint:
    """For each moment what the model would like to write: {text: chance}. A token goes on by one step, nothing too."""
    def __init__(self, moments):
        self.moments, self.largest = moments, 0

    def run(self, _names, given):
        batch = len(given["targets"])
        self.largest = max(self.largest, batch)
        out = np.full((batch, len(VOCABULARY) + 3), -30, np.float32)
        out[:, len(VOCABULARY) + 1] = 0   # the length of the step: 0, 1 or 2
        for text, chance in self.moments[int(given["encoder_outputs"][0, 0, 0])].items():
            out[:, IDS[text]] = np.log(chance)
        return out, given["input_states_1"] + 1, given["input_states_2"]


def model(*moments):
    empty = np.zeros((2, 1, 4), np.float32)
    sound = np.arange(len(moments), dtype=np.float32)[None, :, None]

    def decoding(_sound, _lengths):   # as onnx_asr does it: always the most likely
        best = [IDS[max(m, key=m.get)] for m in moments]
        yield [i for i in best if i != IDS["<blk>"]], None, None, None
    return SimpleNamespace(
        _vocab=VOCABULARY, _blank_idx=IDS["<blk>"], _max_tokens_per_step=10, _create_state=lambda: (empty, empty),
        _decoder_joint=Joint(moments), _preprocessor=lambda s, n: (s, n), _encode=lambda s, n: (sound, np.array([len(moments)])),
        _decoding=decoding, _decode_tokens=lambda ids, *_: SimpleNamespace(text="".join(VOCABULARY[i] for i in ids)))


KISS_THE = [{" Kis": .3, " die": .695, " K": .005}, {"te": .1, "<blk>": .88, "iste": .02}, {" Test": .99, "<blk>": .01}]


def test_a_word_of_the_list_wins():
    assert words.hear(model(*KISS_THE), np.zeros(9, np.float32), ("Berta",), {}) == "die Test"
    asr = model(*KISS_THE)
    assert words.hear(asr, np.zeros(9, np.float32), ("Kiste",), {}) == "Kiste Test"
    assert 1 < asr._decoder_joint.largest <= words.BEAM, "several texts in one call"


def test_only_if_it_was_nearly_heard():
    asr = model({" die": .9999, " Kis": 1e-7}, {"<blk>": .9999, "te": 1e-7}, {" Test": 1.0})
    assert words.hear(asr, np.zeros(9, np.float32), ("Kiste",), {}) == "die Test"


def test_silence_stays_empty():
    assert words.hear(model({"<blk>": 1.0}, {"<blk>": 1.0}), np.zeros(9, np.float32), ("Kiste",), {}) == ""


def test_words_begin_and_end_where_words_do():
    chase = words.Chase(("Kiste", "Home Assistant"), VOCABULARY)

    def found(text):
        return chase.final(chase.follow(chase.START, text)) / words.BONUS
    assert [found(t) for t in ("Kiste", "die kiste, ja", "Test-Kiste", "Kiste Kiste")] == [1, 1, 1, 2]
    assert [found(t) for t in ("Kist", "Kistenpfennig", "Bierkiste", "Home", "home assistant?")] == [0, 0, 0, 0, 1]
    begun = chase.follow(chase.START, " Kis")
    assert 0 < chase.bonus(begun) < words.BONUS and IDS["te"] in chase.next_ids(begun)
    assert chase.bonus(chase.follow(begun, "n")) == 0, "taken back if it becomes something else"


@pytest.mark.parametrize("plain,other,want", [   # all but the last four are real, 2026-12-27
    ("Kiefti, wie steht dein Akku?", "Kiste, wie steht dein Akku?", "Kiste, wie steht dein Akku?"),
    ("Gehst du Test sagt ja.", "Kiste Test sagt ja.", "Kiste Test sagt ja."),
    ("Kiftetest sagt ja", "Kiste test sagt ja.", "Kiste test sagt ja"),
    ("Cheese to test, sag yeah.", "Kiste test.", "Kiste test, sag yeah."),        # the second search lost the end
    ("Da will ich ein bisschen wie viel Uhr ist.", "", "Da will ich ein bisschen wie viel Uhr ist."),
    ("Kift him off the loss.", "Ik kies het wel even los.", "Kift him off the loss."),   # nothing of the list: nothing changes
    ("Wo hängt der Repiter?", "Wo hängt der Repeater?", "Wo hängt der Repeater?"),
    ("Das ist die Kiste, ja.", "Dies ist die Kiste ja", "Das ist die Kiste, ja."),
    ("Ich habe das gestern schon so gesagt.", "Kiste gesagt.", "Ich habe das gestern schon so gesagt."),
    ("", "Kiste", "Kiste"), ("", "", "")])
def test_only_the_place_of_the_word_changes(plain, other, want):
    assert words.merge(plain, other, ("Kiste", "Repeater")) == want


def test_list_is_read_again(tmp_path, caplog):
    file = tmp_path / "words.txt"
    known = words.WordList(file)
    assert known() == ()
    file.write_text("# names\nKiste\n\n  Home   Assistant \nKiste\nEG\n", encoding="utf-8")
    with caplog.at_level(logging.WARNING):
        assert known() == ("Kiste", "Home Assistant") == known()
    assert len(caplog.records) == 1 and "EG" in caplog.text
    file.write_text("Zoë\n", encoding="utf-8")
    os.utime(file, (1, 1))
    assert known() == ("Zoë",)
    file.unlink()
    assert known() == ()


def test_adapters_use_the_list(tmp_path):
    (tmp_path / "config").mkdir()
    (tmp_path / "config/words.txt").write_text("Kiste\nClaude\n")
    s = Settings({}, tmp_path)
    asked = []
    ears = whisper.create(s)
    ears._model = SimpleNamespace(transcribe=lambda *_a, **k: (asked.append(k["initial_prompt"]), ([], None))[1])
    ears.transcribe("x.wav", "de")
    ears.hints = "Anna"
    ears.transcribe("x.wav", "de")
    assert asked == ["Kiste, Claude", "Anna"]

    ears, sound = parakeet.create(s), np.zeros(9, np.float32)
    ears._model = SimpleNamespace(asr=model(*KISS_THE), recognize=lambda *_a, **_k: "without the list")
    assert ears._recognize(sound, "de") == "Kiste Test"
    ears._model.asr = None   # onnx_asr looks different inside one day: then it goes on as before
    assert ears._recognize(sound, "de") == "without the list"
    ears.known = tuple
    assert ears._recognize(sound, "de") == "without the list"


def test_example_is_a_list():
    assert words.WordList(ROOT / "config.example/words.txt")() == ("Kiste",)
