"""The music of the film (tests/view/music.py) must never cover what is said."""
import sys
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).parents[1] / "view"))
from music import compose, under  # noqa: E402

RATE = 24000
CUE = dict(key=3.2, think=6.6, say=8.8, done=20.0, home=20.8, swap=25.0, tap=26.3, wait=28.9, reply=29.8, said=32.5, card=33.6)


def loudness(x, start, end):
    return 20 * np.log10(np.sqrt(np.mean(x[int(start * RATE):int(end * RATE)] ** 2)) + 1e-9)


def test_silent_while_somebody_talks_to_the_box_and_there_for_the_rest():
    music = compose(CUE, 38, RATE)
    assert np.isfinite(music).all() and np.abs(music).max() <= 1
    loud = loudness(music, 21, 25)
    assert loudness(music, 4.6, 6.4) < loud - 40 and loudness(music, 27.4, 28.8) < loud - 40
    for start, end in ((1, 3), (7, 8.5), (10, 18), (34, 37)):
        assert loudness(music, start, end) > loud - 15, (start, end)
    assert np.abs(music[-10:]).max() < 0.01


def test_steps_back_behind_a_voice():
    voice = np.zeros(6 * RATE, np.float32)
    voice[2 * RATE:4 * RATE] = 0.2
    mixed = under(np.ones(6 * RATE, np.float32), voice, RATE)
    assert mixed[3 * RATE] < 0.3 * mixed[RATE // 2] and mixed[int(1.9 * RATE)] < 0.5 * mixed[0]
    assert np.abs(np.diff(mixed)).max() < 0.001   # no clicks
