"""Learning the voice of the owner by voice: "Learn my voice", five sentences to repeat, and from then on the check is on.

No model is asked, so it works with every brain. Measured on 2026-12-23 with a real lesson: at 0.4 it recognised 236 of 245
older recordings of the owner with the same microphone, 10 of 14 with another one, and none of 15 of other voices (at most 0.17)."""
from __future__ import annotations

import re
import time
from typing import Callable, Optional

from .commands import short

LASTS_S = 10 * 60   # after this pause a recording is a question again


def words(text: str) -> set[str]:
    return set(re.findall(r"\w+", text.lower()))


def repeated(heard: str, sentence: str) -> bool:
    """Half of the words are enough: the speech recognition makes mistakes. A question of its own has fewer."""
    wanted = words(sentence)
    return len(wanted & words(heard)) * 2 >= len(wanted)


class Lesson:
    def __init__(self, lang, owner_min: float, learned: Callable[[], bool]):
        """`learned` is called with a new profile in place, and returns whether the check is on now."""
        self.lang, self.owner_min, self.learned = lang, owner_min, learned
        self.source: Optional[str] = None   # the device that learns, None = no lesson
        self.unchecked = False   # there is nothing to compare with, or the owner has shown the token instead
        self.prints: list = []
        self.until = 0.0

    def running(self, source: str) -> bool:
        return self.source is not None and self.source == source and time.time() < self.until

    def start(self, source: str, unchecked: bool) -> str:
        import speaker
        speaker.extractor()   # may have to be downloaded: better now than after the first sentence
        self.source, self.unchecked, self.prints, self.until = source, unchecked, [], time.time() + LASTS_S
        return self.lang.LESSON_START.format(sentence=self.lang.LESSON_SENTENCES[0])

    def stop(self) -> None:
        self.source, self.prints = None, []

    def hear(self, source: str, recording, text: str) -> str:
        """One recording of the lesson, returns what to say next."""
        import speaker
        if not self.running(source):
            return self.lang.LESSON_OVER
        if short(text, 6) and self.lang.LESSON_CANCEL.search(text):
            self.stop()
            return self.lang.LESSON_CANCELLED
        self.until = time.time() + LASTS_S
        sentences = self.lang.LESSON_SENTENCES
        sentence = sentences[len(self.prints)]
        voiceprint = speaker.embed_file(recording)[0] if repeated(text, sentence) else None
        if voiceprint is None:
            return self.lang.LESSON_AGAIN.format(sentence=sentence)
        self.prints.append(voiceprint)
        if len(self.prints) < len(sentences):
            return self.lang.LESSON_NEXT.format(sentence=sentences[len(self.prints)])
        prints = self.prints
        self.stop()
        if not speaker.learn(source, prints, self.owner_min):
            return self.lang.LESSON_FAILED
        return self.lang.LESSON_DONE if self.learned() else self.lang.LESSON_DONE_CHECK_OFF
