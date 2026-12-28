"""From the brain's text to sound: make it speakable, cut it into parts, voice them while the brain still writes."""
from __future__ import annotations

import logging
import queue
import re
import threading
import time
from pathlib import Path
from typing import Optional

from . import audio

log = logging.getLogger("kiste.speech")

_MARKDOWN = [
    (re.compile(r"```.*?```", re.S), " "),
    (re.compile(r"`([^`]*)`"), r"\1"),
    (re.compile(r"\[([^\]]+)\]\([^)]+\)"), r"\1"),
    (re.compile(r"https?://\S+"), "Link"),
    (re.compile(r"^\s{0,3}#{1,6}\s*", re.M), ""),
    (re.compile(r"^\s*[-*•]\s+", re.M), ""),
    (re.compile(r"[*_~|]+"), ""),
]


PLAY = re.compile(r"\[\[\s*play\s+([^\[\]]{1,40}?)\s*\]\]")   # a sound in the middle of an answer, see apps.Topic.play


def speakable(text: str) -> str:
    for rx, rep in _MARKDOWN:
        text = rx.sub(rep, text)
    return re.sub(r"\s+", " ", text).strip()


def split_sentences(text: str, lang) -> list[str]:
    out: list[str] = []
    for piece in re.split(r"(?<=[.!?…])\s+", text):
        if out and lang.goes_on(out[-1], piece):
            out[-1] += " " + piece
        elif piece:
            out.append(piece)
    return out


class SentenceStream:
    """For brains that write word by word: collects the text and hands it out in whole sentences. The first one comes
    alone, so that the voice starts early; later ones in larger pieces, which sound better."""

    def __init__(self, lang, size: int = 160):
        self.lang, self.size = lang, size
        self._text, self._first = "", True

    def feed(self, text: str) -> list[str]:
        self._text += text
        pieces = split_sentences(self._text, self.lang)
        # The last one may go on. Whether the one before it is over shows only its next word: "on 9. | January"
        if len(pieces) < 2 or len(pieces[-1].split()) < 2:
            return []
        ready = " ".join(pieces[:-1])
        if not self._first and len(ready) < self.size:
            return []
        space = self._text[len(self._text.rstrip()):]   # between two words, needed for the next one
        self._text, self._first = pieces[-1].rstrip() + space, False
        return [ready]

    def rest(self) -> list[str]:
        text, self._text = self._text.strip(), ""
        return [text] if text else []


def chunk_answer(text: str, lang) -> list[str]:
    """First part = first sentence (heard soonest); later parts grow, since generating takes
    about half as long as listening, the next part is ready before the current one has played."""
    chunks: list[str] = []
    for sent in split_sentences(text, lang):
        if not chunks:
            chunks.append(sent)
        elif len(chunks[0]) < 25 and len(chunks) == 1:   # "Okay." alone is too short to be worth a part
            chunks[0] += " " + sent
        elif len(chunks) > 1 and len(chunks[-1]) + len(sent) <= max(160, int(1.5 * len(chunks[-2]))):
            chunks[-1] += " " + sent
        else:
            chunks.append(sent)
    return chunks


class Voice:
    """A TextToSpeech adapter plus everything around it: pronunciation, numbers, pitch, and a second voice as fallback."""

    def __init__(self, tts, lang, lexicon=None, fallback=None, numbers_as_words: bool = True,
                 pitch: float = 1.0):
        self.tts, self.lang, self.lexicon, self.fallback = tts, lang, lexicon, fallback
        self.numbers_as_words, self.pitch = numbers_as_words, pitch

    def prepare(self, text: str) -> str:
        """Only for the voice: box and phone go on showing digits and the original spelling."""
        try:
            text = self.lexicon.apply(text) if self.lexicon else text
        except Exception as e:
            log.warning("pronunciation failed: %s", e)
        if self.numbers_as_words:
            try:
                text = self.lang.numbers_to_words(text)
            except Exception as e:   # better to read digits than nothing
                log.warning("numbers as words failed: %s", e)
        return text

    def _speak(self, tts, text: str) -> bytes:
        data = tts.speak(self.prepare(text))
        if abs(self.pitch - 1.0) > 0.001:
            try:
                data = audio.pitch_wav(data, self.pitch)
            except Exception as e:
                log.warning("pitch shift failed, using original: %s", e)
        return data

    def wav(self, text: str, path: Path) -> Path:
        try:
            data = self._speak(self.tts, text)
        except Exception as e:
            if self.fallback is None:
                raise
            # not reachable: one line says it all, and it comes with every sentence
            log.error("speech output failed (%s), using the fallback voice", e, exc_info=not isinstance(e, OSError))
            data = self._speak(self.fallback, text)
        path.write_bytes(data)
        return path

    def synthesize(self, text: str, out_m4a: Path) -> Path:
        """One fixed sentence as a whole answer. The WAV stays next to it for the box (?format=wav)."""
        wav = self.wav(text, out_m4a.with_suffix(".wav"))
        try:
            audio.wav_to_m4a([wav], out_m4a)
            return out_m4a
        except Exception as e:   # keep the wav if encoding fails
            log.warning("m4a encode failed, serving wav: %s", e)
            return wav


class Reader:
    """Voices text pieces in order on its own thread while the brain keeps working: part1.m4a, part2.m4a …
    appear in the job (field `parts`) as soon as each is ready; finish() then writes answer.m4a with all of it."""

    def __init__(self, jobs, voice: Voice, job_id: str, play=None, wait=None):
        """play: see apps.Topic; wait() is called before every part and returns when the voice is free"""
        self.play, self.wait = play, wait
        self.jobs, self.voice, self.job_id, self.dir = jobs, voice, job_id, jobs.dir(job_id)
        self.wavs: list[Path] = []
        self.parts: list[str] = []
        self.texts: list[str] = []                 # spoken text of each part, the box shows it
        self.first_audio: Optional[float] = None   # time.monotonic() when part 1 was ready
        self._q: "queue.Queue[Optional[tuple[str, bool]]]" = queue.Queue()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()

    def say(self, text: str) -> None:
        for n, piece in enumerate(PLAY.split(text) if self.play else [text]):   # every second one is the key of a sound
            if n % 2:
                self._q.put((piece, True))
            elif piece := speakable(piece).lstrip(".,;:!? " if n else ""):   # the full stop behind a sound
                self._q.put((piece, False))

    def _run(self) -> None:
        while (item := self._q.get()) is not None:
            text, sound = item
            if sound:
                try:
                    self._part(lambda wav: self.play(text, wav))
                    continue
                except LookupError as e:
                    text = str(e.args[0]) if e.args else ""
                except Exception:
                    log.exception("job %s: playing %s failed", self.job_id, text)
                    continue
            for chunk in chunk_answer(text, self.voice.lang):
                if self.wait:
                    self.wait()
                try:   # one by one: if one fails, the rest of the answer still comes
                    self._part(lambda wav: self.voice.wav(chunk, wav) and chunk)
                except Exception:
                    log.exception("job %s: voicing a part failed", self.job_id)

    def _part(self, make) -> None:
        """make(file) writes the sound and returns its text."""
        n = len(self.parts) + 1
        wav = self.dir / f"part{n}.wav"
        text = make(wav)
        audio.wav_to_m4a([wav], self.dir / f"part{n}.m4a")
        self.wavs.append(wav)
        self.parts.append(f"part{n}.m4a")
        self.texts.append(text)
        self.jobs.update(self.job_id, parts=list(self.parts), part_texts=list(self.texts))
        if self.first_audio is None:
            self.first_audio = time.monotonic()

    def finish(self) -> Optional[Path]:
        self._q.put(None)
        self._thread.join()
        if not self.wavs:
            return None
        out = self.dir / "answer.m4a"
        audio.wav_to_m4a(self.wavs, out)
        return out   # partN.wav stay: the box fetches the parts as WAV or MP3
