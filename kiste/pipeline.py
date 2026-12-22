"""The way of every question: recording -> words -> brain -> voice. One worker, one question after the other."""
from __future__ import annotations

import logging
import queue
import threading
import time
from contextlib import closing
from datetime import datetime
from typing import Optional

from .commands import command
from .contracts import BrainError, Done, Say, Turn
from .conversation import Interruptions
from .jobs import Jobs, is_done
from .lesson import Lesson
from .profiles import Profile
from .speech import Reader, Voice
from .voices import FOREIGN, VoiceCheck

log = logging.getLogger("kiste.pipeline")

LATE_AFTER_S = 120   # from this delay on, the brain is told when the question was recorded
MAX_TRIES = 3   # a question during which the server died this often is not tried again: it may be the reason


class Spoken(RuntimeError):
    """An error whose text may be read out as it is."""


class Pipeline:
    def __init__(self, jobs: Jobs, stt, voice: Voice, lang, voices: VoiceCheck, owner: Profile, kids: Profile,
                 interruptions: Interruptions, lesson: Lesson, switch_kids):
        self.lesson, self.switch_kids = lesson, switch_kids
        self.jobs, self.stt, self.voice, self.lang, self.voices = jobs, stt, voice, lang, voices
        self.owner, self.kids, self.interruptions = owner, kids, interruptions
        self.queue: "queue.Queue[str]" = queue.Queue()
        self._last = time.monotonic()   # when the last question was finished

    def idle_s(self) -> float:
        """Seconds since the last question was finished, 0 while one is running or waiting, or a voice is being learned."""
        return 0.0 if self.queue.unfinished_tasks or self.lesson.running(self.lesson.source or "") else time.monotonic() - self._last

    # ------------------------------------------------------------------ worker

    def start(self) -> None:
        threading.Thread(target=self.work, daemon=True).start()
        for job in self.jobs.all():
            if is_done(job):
                continue
            if job.get("tries", 0) >= MAX_TRIES:
                log.error("job %s: the server did not survive it %d times, giving up", job["id"], job["tries"])
                self.jobs.update(job["id"], status="error", error=self.lang.FAILED)
                continue
            log.info("requeue %s", job["id"])
            self.queue.put(job["id"])

    def work(self) -> None:
        while True:
            job_id = self.queue.get()
            try:
                self.process(job_id)
            except Exception:   # e.g. disk full while saving: the only worker must not die of it
                log.exception("job %s: processing aborted", job_id)
                try:
                    self.jobs.update(job_id, status="error", error=self.lang.FAILED)
                except Exception:
                    log.exception("job %s: could not save the error", job_id)
            finally:
                self._last = time.monotonic()
                self.queue.task_done()

    # ------------------------------------------------------------------ one question

    def process(self, job_id: str) -> None:
        job = self.jobs.load(job_id)
        if not job or is_done(job):
            return
        started = time.monotonic()
        self.jobs.update(job_id, tries=job.get("tries", 0) + 1)
        who = "owner"
        reader = entry = None
        timings: dict = {}
        said: list[str] = []
        profile = self.owner
        try:
            who = self.voices.classify(job_id)
            job = self.jobs.load(job_id)
            timings = dict(job.get("timings") or {})
            if who in ("reject", "unclear"):
                return self._refuse(job, who, timings)
            if who == "kids":
                profile = self.kids
                self._keep_cut(job)   # a child interrupted the owner's answer: the owner's next question gets the note
            text = self._words(job, profile, timings)
            if not text and not job.get("lesson"):
                if profile.foreign:
                    return self._fixed(job_id, profile.not_understood, timings)
                raise Spoken(profile.not_understood)
            if job.get("lesson") and not profile.foreign:
                return self._lesson(job, text, timings)
            fresh, wish = bool(job.get("new")), command(text, self.lang)
            if profile.foreign and wish != "new":
                wish = None   # the rest is only for the owner
            if wish == "learn":
                return self._start_lesson(job, who, timings)
            if wish in ("kids_on", "kids_off", "kids_state"):
                return self._fixed(job_id, self._kids_mode(wish, who), timings)
            if m := self.lang.NEW_PHRASE.match(text):
                fresh, text = True, text[m.end():].strip()
            elif wish == "new":
                fresh, text = True, ""
            if fresh and (profile.foreign or not text or not profile.brain.capabilities.sessions):
                profile.memory.reset()
            if not text:
                return self._fixed(job_id, self.lang.NEW_CONVERSATION, timings)
            if profile.diary and profile.diary.limit_reached():
                return self._fixed(job_id, self.lang.KIDS_LIMIT, timings)

            self.jobs.update(job_id, status="thinking", parts=[])   # a requeued job starts its parts over
            t = time.monotonic()
            reader = Reader(self.jobs, self.voice, job_id)

            def say(piece: str) -> None:   # interim updates are voiced (and shown) while the brain works on
                said.append(piece.strip())
                self.jobs.update(job_id, answer=" ".join(said))
                reader.say(piece)

            prompt = text if profile.foreign else self._with_notes(job, who, text)
            if profile.diary:
                entry = profile.diary.question(text)
            session = self._ask(profile, prompt, fresh, say)
            answer = " ".join(said)
            if entry is not None:
                if not answer.strip():
                    raise RuntimeError("empty answer")
                profile.diary.answer(entry, answer)
                entry = None
            profile.memory.remember(text, answer, session)
            timings["claude"] = round(time.monotonic() - t, 1)
            self.jobs.update(job_id, status="speaking", answer=answer, timings=timings,
                             **({} if profile.foreign else {"session_id": session}))
            t = time.monotonic()
            if not answer.strip():
                reader.say(self.lang.FINISHED)
            done, reader = reader, None
            audio = done.finish()
            if audio is None:
                raise RuntimeError("nothing could be voiced")
            if not profile.foreign:
                timings["tts"] = round(time.monotonic() - t, 1)   # what was still left to voice at the end
                if done.first_audio:
                    timings["first_audio"] = round(done.first_audio - started, 1)
            self.jobs.update(job_id, status="done", audio=audio.name, timings=timings)
            log.info("job %s done (%s) %s", job_id, profile.name, timings)
        except Exception as e:
            if isinstance(e, Spoken):
                log.info("job %s: %s", job_id, e)
            else:
                log.exception("job %s failed (%s)", job_id, profile.name)
            if entry is not None:
                profile.diary.answer(entry, (" ".join(said) + f" {self.lang.CUT_OFF}").strip())
            if reader is None and not profile.foreign:   # failed before the brain was asked: pass the note on
                self._keep_cut(job)
            self._report(job_id, profile, e, reader, bool(said), timings)

    def _listen(self, job: dict) -> str:
        text = self.stt.transcribe(self.jobs.dir(job["id"]) / job["input"], self.lang.CODE)
        return self.lang.MISHEARD_NAME.sub(r"\g<1>Kiste", text, count=1)

    def _words(self, job: dict, profile: Profile, timings: dict) -> str:
        if text := job.get("transcript") or "":
            return text
        self.jobs.update(job["id"], status="transcribing")
        t = time.monotonic()
        try:
            text = self._listen(job)
        finally:
            if profile.foreign:
                self.jobs.drop_recording(job["id"])
        timings["stt"] = round(time.monotonic() - t, 1)
        self.jobs.update(job["id"], transcript=text, timings=timings)
        return text

    def _ask(self, profile: Profile, prompt: str, fresh: bool, say) -> Optional[str]:
        """Returns the session to go on with."""
        turn = Turn(prompt, profile.instructions, None if fresh else profile.memory.session(),
                    self.lang.CONVERSATION_TITLE.format(now=datetime.now()), () if fresh else profile.memory.history())
        try:
            return self._run(profile, turn, say)
        except BrainError as e:
            if e.kind != "session_lost" or turn.session is None:
                raise
            log.warning("session %s is gone, starting a new conversation", turn.session)
            return self._run(profile, Turn(turn.text, turn.instructions, None, turn.title), say)

    @staticmethod
    def _run(profile: Profile, turn: Turn, say) -> Optional[str]:
        session = None
        with closing(profile.brain.ask(turn)) as events:   # closing: if speaking fails, the brain is stopped, too
            for event in events:
                if isinstance(event, Say):
                    say(event.text)
                elif isinstance(event, Done):
                    session = event.session
        return session

    # ------------------------------------------------------------------ answers without a brain

    def _fixed(self, job_id: str, answer: str, timings: dict) -> None:
        audio = self.voice.synthesize(answer, self.jobs.dir(job_id) / "answer.m4a")
        self.jobs.update(job_id, status="done", answer=answer, audio=audio.name, timings=timings)

    def _lesson(self, job: dict, text: str, timings: dict) -> None:
        if command(text, self.lang) == "learn":   # from the beginning
            return self._start_lesson(job, job["who"], timings)
        self._fixed(job["id"], self.lesson.hear(job.get("source") or "", self.jobs.dir(job["id"]) / job["input"], text), timings)

    def _start_lesson(self, job: dict, who: str, timings: dict, unchecked: bool = False) -> None:
        """Somebody who has been recognised may learn anew. Text needs the token, so the sentences after it are the owner's."""
        if who == "short":
            return self._fixed(job["id"], self.lang.TOO_SHORT, timings)
        source = (job.get("source") or "").removesuffix("-text")   # typed on the phone, spoken on the phone
        again = self.lesson.running(source) and self.lesson.unchecked
        self._fixed(job["id"], self.lesson.start(source, unchecked or again or not job.get("input")), timings)

    def _kids_mode(self, wish: str, who: str) -> str:
        if wish == "kids_state":
            return self.lang.KIDS_IS_ON if self.voices.mode == "on" and self.kids.brain_ready() else self.lang.KIDS_IS_OFF
        if who == "short":   # not checked
            return self.lang.TOO_SHORT
        if wish == "kids_on" and self.voices.mode != "on":
            return self.lang.KIDS_NEEDS_VOICE
        if wish == "kids_on" and not self.kids.could_run():
            return self.lang.KIDS_NOT_READY
        self.switch_kids(wish == "kids_on")
        return self.lang.KIDS_ON if wish == "kids_on" else self.lang.KIDS_OFF

    def _refuse(self, job: dict, who: str, timings: dict) -> None:
        if (job.get("speaker") or {}).get("not_learned") and command(self._listen(job), self.lang) == "learn":
            return self._start_lesson(job, who, timings, unchecked=True)   # there is no owner yet: it is the first one who asks
        if self.kids.brain_ready():
            self.jobs.drop_recording(job["id"])   # could be a child
        self._keep_cut(job)
        check = job.get("speaker") or {}
        message = (self.lang.NO_VOICE_LEARNED if check.get("not_learned") else
                   self.lang.TOO_SHORT if who == "unclear" and not check.get("failed") else self.lang.UNKNOWN_VOICE)
        audio = self.voice.synthesize(message, self.jobs.dir(job["id"]) / "answer.m4a")
        self.jobs.update(job["id"], status="error", error=message, answer=message, audio=audio.name, timings=timings)

    def _report(self, job_id: str, profile: Profile, e: Exception, reader: Optional[Reader], said: bool,
                timings: dict) -> None:
        """Say what went wrong in one plain sentence. Details go to the log, and to job.json only for the owner: they
        can contain paths or account data."""
        message, audio = self.spoken_error(profile, e), None
        try:
            if reader is not None:
                if said:   # the user hears (or will hear) the beginning as parts: the error is one more part
                    reader.say(message)
                audio = reader.finish()
            audio = audio or self.voice.synthesize(message, self.jobs.dir(job_id) / "answer.m4a")
        except Exception:
            log.exception("job %s: could not voice the error", job_id)
        detail = {} if profile.foreign else {"detail": (str(e) or message)[:1000]}
        self.jobs.update(job_id, status="error", error=message, audio=audio and audio.name, timings=timings, **detail)

    def spoken_error(self, profile: Profile, e: Exception) -> str:
        if profile.foreign:
            return profile.failed
        if isinstance(e, Spoken):
            return str(e)
        if isinstance(e, BrainError):
            return {"limit": self.lang.LIMIT, "timeout": self.lang.TIMEOUT}.get(e.kind, profile.failed)
        return profile.failed

    # ------------------------------------------------------------------ notes for the brain

    def _with_notes(self, job: dict, who: str, text: str) -> str:
        notes = []
        waiting = self.interruptions.take()   # an earlier interruption whose recording had failed
        if missed := self._missed(job.get("cut")) or self._missed(waiting):
            notes.append(self.lang.interrupted_note(self.owner.called, missed))
        if late := self.late_note(job.get("recorded_at")):
            notes.append(late)
        if who == "short" and self.voices.mode == "on":
            notes.insert(0, self.lang.UNVERIFIED)
        return "\n".join([*notes, text])

    def late_note(self, recorded_at: Optional[int]) -> str:
        if not recorded_at or time.time() - recorded_at < LATE_AFTER_S:
            return ""
        return self.lang.late_note(self.owner.called, datetime.fromtimestamp(recorded_at).astimezone(),
                                   datetime.now().astimezone().date())

    def _missed(self, cut: Optional[dict]) -> str:
        """The part of an interrupted answer that was not heard."""
        old = self.jobs.load((cut or {}).get("job") or "") if cut else None
        if not old or old.get("who") in FOREIGN:   # not the owner's conversation
            return ""
        missed = " ".join(t.strip() for t in (old.get("part_texts") or [])[int(cut.get("heard") or 0):] if t.strip())
        return missed[:1500] + " …" if len(missed) > 1500 else missed

    def _keep_cut(self, job: dict) -> None:
        cut = job.get("cut")
        if cut and (self.jobs.load(cut.get("job") or "") or {}).get("who") not in FOREIGN:
            self.interruptions.keep(cut)
