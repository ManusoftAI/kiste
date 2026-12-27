"""Words the speech recognition should know: names, places, devices, one per line in config/words.txt.

Read again as soon as the file changes, without a restart. Whisper gets them as hints. Parakeet takes no hints, for it hear()
searches a second time: it follows several possible texts at once, and one that spells a word of the list gets a bonus.
Whatever else is different in that text is ignored, see merge(): the list can only change the place where its word is.
"""
from __future__ import annotations

import logging
import re
import threading
from difflib import SequenceMatcher
from functools import lru_cache
from pathlib import Path

import numpy as np

log = logging.getLogger("kiste.words")

BONUS = 7.0     # for a whole word, in log probability. Of 60 short recordings that mostly began with "Kiste" 14 had it right without,
                # 26 with 3, 43 with 7, 49 with 9, but there the word came twice
BEAM = 4        # texts that are followed at once. The model takes them together, that costs hardly more than one
FAR = 9.0       # what is so much worse than the best text is given up
SHORTEST = 3    # letters: anything shorter would be heard everywhere


class WordList:
    def __init__(self, path: Path):
        self.path = path
        self._lock = threading.Lock()
        self._seen: object = None
        self._words: tuple[str, ...] = ()

    def __call__(self) -> tuple[str, ...]:
        with self._lock:
            seen = self.path.stat().st_mtime_ns if self.path.is_file() else None
            if seen != self._seen:
                lines = self.path.read_text(encoding="utf-8").splitlines() if seen else []
                words = dict.fromkeys(" ".join(w.split()) for w in lines if w.strip() and not w.lstrip().startswith("#"))
                self._words = tuple(w for w in words if len(w) >= SHORTEST)
                self._seen = seen
                log.info("words to know: %d", len(self._words))
                if short := [w for w in words if len(w) < SHORTEST]:
                    log.warning("words.txt: too short, left out: %s", ", ".join(short))
            return self._words


class Chase:
    """How far a text has come with the words. State: (words found, begun words as (word, letters so far), last letter)."""
    START = (0, (), " ")

    def __init__(self, words: tuple[str, ...], vocabulary: dict[int, str]):
        self.words = [w.casefold() for w in words]
        self._ids: dict[str, list[int]] = {}
        for i, text in vocabulary.items():
            self._ids.setdefault(text.casefold(), []).append(i)
        self.openers = np.array(sorted({i for w in self.words for i in self._beginnings(" " + w) + self._beginnings(w)}), int)

    def _beginnings(self, rest: str) -> list[int]:
        return [i for n in range(1, len(rest) + 1) for i in self._ids.get(rest[:n], ())]

    @lru_cache(maxsize=4096)
    def next_ids(self, state) -> tuple[int, ...]:
        """Tokens that go on with a begun word: offered to the search even if the model has better ideas."""
        return tuple(i for w, n in state[1] for i in self._beginnings(self.words[w][n:]))

    @lru_cache(maxsize=65536)
    def follow(self, state, text: str):
        found, begun, last = state
        for c in text.casefold():
            letter, now = c.isalnum(), []
            for w, n in begun:
                if n == len(self.words[w]):
                    found += not letter   # "Kiste," is the word, "Kistenpfennig" is not
                elif self.words[w][n] == c:
                    now.append((w, n + 1))
            if letter and not last.isalnum():
                now += [(w, 1) for w, word in enumerate(self.words) if word[0] == c]
            begun, last = tuple(now), c
        return found, begun, last

    def bonus(self, state) -> float:
        return BONUS * (state[0] + max((n / len(self.words[w]) for w, n in state[1]), default=0))

    def final(self, state) -> float:
        return BONUS * self.follow(state, " ")[0]


def search(asr, sound: np.ndarray, chase: Chase) -> str:
    """The best text for one recording if the words count more. `asr`: a TDT model of onnx_asr, `sound`: what its encoder made of it."""
    vocabulary, blank = asr._vocab, asr._blank_idx
    size, end = len(vocabulary), len(sound)
    ahead: list[dict] = [{} for _ in range(end + 1)]   # by the time they go on: tokens -> (score, chase, state of the model)
    ahead[0][()] = (0.0, chase.START, asr._create_state())

    def best(texts: dict) -> list:
        return sorted(texts.items(), key=lambda x: -x[1][0] - chase.bonus(x[1][1]))[:BEAM]

    def put(where: dict, tokens, text) -> None:
        if tokens not in where or where[tokens][0] < text[0]:
            where[tokens] = text

    for t in range(end):
        now, ahead[t] = best(ahead[t]), {}
        for _ in range(asr._max_tokens_per_step):
            if now:
                limit = now[0][1][0] + chase.bonus(now[0][1][1]) - FAR
                now = [x for x in now if x[1][0] + chase.bonus(x[1][1]) >= limit]
            if not now:
                break
            out, s1, s2 = asr._decoder_joint.run(["outputs", "output_states_1", "output_states_2"], {
                "encoder_outputs": np.repeat(sound[t][None, :, None], len(now), axis=0),
                "targets": np.array([[tokens[-1] if tokens else blank] for tokens, _ in now], np.int32),
                "target_length": np.ones(len(now), np.int32),
                "input_states_1": np.concatenate([x[2][0] for _, x in now], axis=1),
                "input_states_2": np.concatenate([x[2][1] for _, x in now], axis=1)})
            out = out.reshape(len(now), -1)
            chance = out[:, :size] - np.logaddexp.reduce(out[:, :size], axis=1, keepdims=True)
            steps = out[:, size:].argmax(axis=1)
            same: dict = {}
            for i, (tokens, (score, state, model)) in enumerate(now):
                step, row = int(steps[i]), chance[i]
                put(ahead[min(t + max(step, 1), end)], tokens, (score + row[blank], state, model))
                openers = chase.openers[row[chase.openers] > -FAR - BONUS]
                for k in {*np.argpartition(-row, BEAM)[:BEAM].tolist(), *openers.tolist(), *chase.next_ids(state)} - {blank}:
                    after = chase.follow(state, vocabulary[k])
                    if score + row[k] + chase.bonus(after) >= limit:
                        put(ahead[min(t + step, end)] if step else same, (*tokens, k),
                            (score + row[k], after, (s1[:, i:i + 1], s2[:, i:i + 1])))
            now = best(same)
        for tokens, text in now:   # did not get on from here
            put(ahead[t + 1], tokens, text)
    tokens = max(ahead[end].items(), key=lambda x: x[1][0] + chase.final(x[1][1]))[0] if ahead[end] else ()
    return "".join(vocabulary[k] for k in tokens).strip()


def merge(plain: str, other: str, words: tuple[str, ...]) -> str:
    """`plain`, only with the places from `other` where that has a word of the list."""
    listed = re.compile(rf"(?<!\w)(?:{'|'.join(map(re.escape, sorted(words, key=len, reverse=True)))})(?!\w)", re.I)
    a, b = plain.split(), other.split()
    bare = [[re.sub(r"\W+", "", w).casefold() for w in x] for x in (a, b)]
    out = []
    for what, a1, a2, b1, b2 in SequenceMatcher(None, *bare, autojunk=False).get_opcodes():
        old, new = a[a1:a2], b[b1:b2]
        more = len(listed.findall(" ".join(new))) - len(listed.findall(" ".join(old)))
        out += new if more > 0 and len(old) <= len(new) + 2 else old   # it must not swallow half a sentence
    return " ".join(out)


def hear(asr, samples: np.ndarray, words: tuple[str, ...], chases: dict) -> str:
    """Recognise a recording (16 kHz) with a Parakeet model of onnx_asr and a list of words. `chases`: remembers the last list."""
    sound, lengths = asr._encode(*asr._preprocessor(samples[None], np.array([len(samples)], np.int64)))
    plain = asr._decode_tokens(*next(iter(asr._decoding(sound, lengths)))).text.strip()
    if words not in chases:
        chases.clear()
        chases[words] = Chase(words, asr._vocab)
    return merge(plain, search(asr, sound[0][:int(lengths[0])], chases[words]), words)
