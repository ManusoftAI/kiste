"""Music for the film, made of plucked strings and a marimba. It follows the story: it sneaks in, falls silent as soon as
somebody talks to the box, ticks while the box thinks, and steps back behind every voice. Nothing here is a recording."""
import numpy as np

BEAT = 60 / 126


class Score:
    def __init__(self, seconds: float, rate: int):
        self.rate, self.out, self.noise = rate, np.zeros(int(seconds * rate) + 1, np.float32), np.random.default_rng(1)

    def add(self, at: float, wave: np.ndarray, loud: float) -> None:
        start = round(at * self.rate)
        part = self.out[start:start + len(wave)]
        part += (wave[:len(part)] * loud).astype(np.float32)

    def _tone(self, note: float, seconds: float, partials) -> np.ndarray:
        """partials: (multiple of the frequency, loudness, seconds until it has faded to a third)"""
        t = np.arange(int(seconds * self.rate)) / self.rate
        f = 440 * 2 ** ((note - 69) / 12)
        wave = sum(a * np.sin(2 * np.pi * f * k * t) * np.exp(-t / d) for k, a, d in partials if f * k < self.rate * 0.45)
        soft = int(0.002 * self.rate)
        wave[:soft] *= np.linspace(0, 1, soft)
        wave[-200:] *= np.linspace(1, 0, 200)
        return wave

    def pluck(self, at: float, note: float, loud: float = 1.0) -> None:
        self.add(at, self._tone(note, 0.9, [(k, np.sin(np.pi * k * 0.22) / k, 0.30 / (1 + 0.35 * k)) for k in range(1, 13)]), 0.30 * loud)

    def bass(self, at: float, note: float, loud: float = 1.0) -> None:
        self.add(at, self._tone(note, 1.1, [(k, np.sin(np.pi * k * 0.3) / k ** 0.8, 0.45 / (1 + 0.25 * k)) for k in range(1, 10)]), 0.36 * loud)

    def marimba(self, at: float, note: float, loud: float = 1.0) -> None:
        self.add(at, self._tone(note, 1.0, [(1, 1, 0.28), (4, 0.22, 0.07), (10, 0.06, 0.025)]), 0.26 * loud)

    def snap(self, at: float, loud: float = 1.0) -> None:
        n = int(0.09 * self.rate)
        hiss = np.diff(self.noise.standard_normal(n + 1)) * np.exp(-np.arange(n) / self.rate / 0.014)
        self.add(at, hiss, 0.055 * loud)

    def chord(self, at: float, notes, loud: float = 1.0) -> None:
        for i, note in enumerate(notes):
            self.pluck(at + i * 0.012, note, loud * 0.5)


# bass (two notes), chord, melody as (eighth, note); F, Dm, Gm, C7
THEME = (((41, 48), (57, 60, 65), ((0, 72), (1, 74), (2, 77), (4, 69), (5, 72))),
         ((38, 45), (57, 62, 65), ((0, 74), (2, 69), (3, 72), (4, 74), (6, 77))),
         ((43, 50), (58, 62, 67), ((0, 79), (1, 77), (2, 74), (4, 70), (5, 74))),
         ((36, 43), (58, 64, 67), ((0, 72), (2, 76), (4, 79), (6, 82))))


def eighth(n: int) -> float:
    """Seconds from the start of the bar, with swing."""
    return (n // 2 + (0.62 if n % 2 else 0)) * BEAT


def theme(s: Score, start: float, end: float, loud: float = 1.0) -> None:
    for bar in range(99):
        at = start + bar * 4 * BEAT
        (low, high), chord, melody = THEME[bar % 4]
        events = [(0, s.bass, low, 1), (4, s.bass, high, 0.9)] + [(n, s.chord, chord, 0.6) for n in (2, 6)] + [(n, s.marimba, m, 1) for n, m in melody]
        for n, play, what, l in events:
            if at + eighth(n) < end - 0.12:
                play(at + eighth(n), what, l * loud)
        for n in (2, 6):
            if at + eighth(n) < end - 0.12:
                s.snap(at + eighth(n), 0.6 * loud)
        if at > end:
            return


def sneak(s: Score, start: float, end: float, loud: float = 1.0) -> None:
    """On tiptoe: D minor, down in half steps."""
    line = (50, 57, 53, 57, 52, 57, 51, 57)
    for n in range(999):
        at = start + n * BEAT
        if at >= end - 0.12:
            return
        s.pluck(at, line[n % 8], loud)
        if n % 4 == 3:
            s.pluck(at + 0.62 * BEAT, 69 - n % 8 // 4, 0.5 * loud)


def compose(cue: dict[str, float], seconds: float, rate: int) -> np.ndarray:
    """cue: seconds of key, think, say, done, home, swap, tap, wait, reply, said, card"""
    s = Score(seconds, rate)
    sneak(s, cue["key"] - 6 * BEAT, cue["key"], 1.5)
    for n in range(99):                                       # thinking: a clock that gets nervous
        at = cue["think"] + n * BEAT / 2
        if at > cue["say"] - 0.1:
            break
        s.marimba(at, (74, 69)[n % 2] + n // 4, 0.35 + 0.04 * n)
    sneak(s, cue["say"] + BEAT, cue["done"], 0.8)
    s.bass(cue["done"], 45), s.bass(cue["done"] + 0.62 * BEAT, 40)   # A, C7: the next one is F
    theme(s, cue["home"], cue["tap"])
    for i, note in enumerate((65, 67, 69, 72, 74, 77, 79, 81, 84)):   # the phone comes up
        s.marimba(cue["swap"] + 0.2 + i * 0.055, note, 0.5)
    s.snap(cue["tap"], 1.3)
    s.marimba(cue["wait"], 72, 0.6), s.marimba(cue["wait"] + 0.62 * BEAT, 77, 0.6)
    s.bass(cue["said"] + 0.12, 48, 1.2), s.bass(cue["said"] + 0.12 + 0.62 * BEAT, 41, 1.3)   # mustard: ba-dum
    s.snap(cue["said"] + 0.12 + 0.62 * BEAT, 1.5)
    at = cue["card"]
    theme(s, at, at + 6 * BEAT)
    for n, note in ((6, 72), (6.62, 74), (7, 76)):
        s.marimba(at + n * BEAT, note)
    s.bass(at + 7 * BEAT, 36), s.bass(at + 8 * BEAT, 41, 1.2), s.chord(at + 8 * BEAT, (57, 60, 65, 69), 1.2)
    s.marimba(at + 8 * BEAT, 77, 1.2), s.marimba(at + 8 * BEAT + 0.05, 84, 0.7), s.snap(at + 8 * BEAT)

    n = int(0.5 * rate)                                       # a small room
    room = s.noise.standard_normal(n) * np.exp(-np.arange(n) / rate / 0.11)
    size = len(s.out) + n
    wet = np.fft.irfft(np.fft.rfft(s.out, size) * np.fft.rfft(room / np.sqrt(np.sum(room ** 2)), size), size)[:len(s.out)]
    out = s.out + 0.22 * wet
    fade = int(0.4 * rate)
    out[-fade:] *= np.linspace(1, 0, fade)
    return (out / np.abs(out).max()).astype(np.float32)


def under(music: np.ndarray, voice: np.ndarray, rate: int, loud: float = 0.55, behind_voice: float = 0.28) -> np.ndarray:
    """The music at its loudness, quieter as long as somebody talks (a little before and after as well)."""
    step = rate // 50
    talks = np.abs(voice[:len(voice) // step * step]).reshape(-1, step).max(1) > 0.02
    talks = np.convolve(talks, np.ones(25), "same") > 0       # a quarter of a second to both sides
    gain = np.convolve(np.pad(np.where(talks, behind_voice, 1.0), 6, "edge"), np.ones(13) / 13, "valid")
    return music * loud * np.interp(np.arange(len(music)), np.arange(len(gain)) * step, gain).astype(np.float32)
