"""The way of every question: recording -> words -> brain -> voice. One worker, one question after the other. Only what the owner
adds while the brain works goes past the queue, to the brain that is at it, see _pass_on()."""
from __future__ import annotations

import logging
import re
import queue
import threading
import time
from collections import deque
from contextlib import closing, contextmanager
from dataclasses import replace
from datetime import datetime, timezone
from pathlib import Path
from typing import Callable, Optional, Sequence

from .commands import BOX, able, command, other_server
from .do import Wishes
from .contracts import BrainError, Done, FollowUps, Say, Turn
from .conversation import Interruptions
from .cursors import Cursors, shown
from .dictation import without_enter
from .jobs import Jobs, is_done
from .lesson import Lesson
from .profiles import Profile
from .speech import PLAY, Reader, Voice
from .voices import FOREIGN, VoiceCheck

log = logging.getLogger("kiste.pipeline")

LATE_AFTER_S = 120   # from this delay on, the brain is told when the question was recorded
# The box sends what it has saved in one go. All of it becomes one question with one answer: whoever comes home would otherwise
# have to tap through the answers one by one, no longer knowing what each belongs to.
GATHER_S = 8         # no further recording for this long: that was all (weak Wi-Fi needs 5 s for a long one)
GATHER_MAX_S = 60
GAP_MAX_S = 300      # what was sent late waits at most this long for a pause in the conversation
MAX_TRIES = 3   # a question during which the server died this often is not tried again: it may be the reason


class Spoken(RuntimeError):
    """An error whose text may be read out as it is."""


class Answer:
    """What the brain says for one job."""

    def __init__(self, reader: Reader, job_id: str, timings: dict, started: float):
        self.reader, self.job_id, self.timings, self.started = reader, job_id, timings, started
        self.asked = time.monotonic()
        self.said: list[str] = []


class Running:
    """The question the brain is at. If the owner adds something, everything from then on belongs to the job of that: the box does
    not go on with an answer somebody has talked into."""

    def __init__(self, job: dict):
        self.job, self.follow_ups = job, FollowUps()
        self.lock = threading.Lock()   # whose answer it is does not change while something is being said
        self.answer: Optional[Answer] = None
        self.asked: list[str] = []
        self.said: list[str] = []      # in all of its answers


class InTurn:
    """A lock that is given out in the order of the tickets. A plain one goes to whichever thread happens to wake up first."""

    def __init__(self):
        self._line: deque[object] = deque()
        self._moved = threading.Condition()

    def ticket(self) -> object:
        mine = object()
        with self._moved:
            self._line.append(mine)
        return mine

    @contextmanager
    def turn(self, ticket: object):
        with self._moved:
            self._moved.wait_for(lambda: self._line[0] is ticket)
        try:
            yield
        finally:
            with self._moved:
                self._line.popleft()
                self._moved.notify_all()


class Pipeline:
    def __init__(self, jobs: Jobs, stt, voice: Voice, lang, voices: VoiceCheck, owner: Profile, kids: Profile,
                 interruptions: Interruptions, lesson: Lesson, switch_kids, topic=None, follow_ups: bool = True,
                 follow_up_reply: bool = True):
        """topic("app:key") -> apps.Topic, or LookupError with what to say. follow_ups, follow_up_reply: see [owner] in kiste.toml"""
        self.follow_ups = follow_ups and owner.brain.capabilities.follow_ups
        self.follow_up_reply = follow_up_reply
        self.wishes = Wishes(jobs.folder.parent)   # what the brain lets the box do
        self._running: Optional[Running] = None
        self._waiting: set[str] = set()    # questions of the owner in the queue: nothing said later may overtake them
        self._ahead = InTurn()             # what is said while the brain works is taken in one by one, as it came
        self.topic = topic
        self.cursors = Cursors()
        self.took: Callable[[int, float], None] = lambda recordings, seconds: None   # told how long recordings sent late took
        self.lesson, self.switch_kids = lesson, switch_kids
        self.jobs, self.stt, self.voice, self.lang, self.voices = jobs, stt, voice, lang, voices
        self.owner, self.kids, self.interruptions = owner, kids, interruptions
        self.queue: "queue.Queue[str]" = queue.Queue()
        # Recordings sent late have a worker of their own: their answer takes minutes, and whoever asks something meanwhile should
        # neither wait for it nor get both mixed up. Not with a brain that cannot go on with one session twice.
        can = owner.brain.capabilities
        self.late_queue: Optional["queue.Queue[str]"] = queue.Queue() if can.forks or not can.sessions else None
        self._apart = threading.local()    # .on: this is that worker, .known: when its answer was, only the voice was missing
        self._ears = threading.Lock()      # the speech recognition is used by the worker and by submit()
        self._last = time.monotonic()   # when the last question was finished

    def submit(self, job_id: str) -> None:
        """A new question. Those wait for each other, but one in which nothing was said has nothing to wait for: it was
        answered with "I did not understand anything" only when the question before was done, a minute later."""
        job = self.jobs.load(job_id) or {}
        now = self._running
        if now and self._adds_to(job, now.job):
            threading.Thread(target=self._submit_ahead, args=(job_id, self._ahead.ticket(), now), daemon=True).start()
        elif (job.get("who") == "short" and job.get("input") and not job.get("lesson") and not self.late(job)
                and self.queue.unfinished_tasks):
            threading.Thread(target=self._submit_ahead, args=(job_id, self._ahead.ticket()), daemon=True).start()
        else:
            self._put(job_id, job)

    def _put(self, job_id: str, job: dict) -> None:
        if self.late_queue is not None and self.late(job):
            return self.late_queue.put(job_id)
        if job.get("who") not in FOREIGN:
            self._waiting.add(job_id)
        self.queue.put(job_id)

    def _submit_ahead(self, job_id: str, ticket: object, now: Optional[Running] = None) -> None:
        job: dict = {}
        with self._ahead.turn(ticket):
            try:
                started = time.monotonic()
                job = self.jobs.load(job_id) or {}
                timings = dict(job.get("timings") or {})
                text = self._words(job, self.owner, timings)
                if not text:
                    self._keep_cut(job)
                    return self._report(job_id, self.owner, self._nothing_said(job_id), None, False, timings)
                if self._dictated(job, text, timings):
                    return
                if now and self._pass_on(job, text, timings, started, now):
                    return
            except Exception:
                log.exception("job %s: not taken in ahead", job_id)
            self._put(job_id, job)

    # ------------------------------------------------------------------ said while the brain works

    def _adds_to(self, job: dict, running: dict) -> bool:
        """The same person at the same device, in the same conversation. Everything else waits for its turn."""
        return bool(self.follow_ups and job.get("who") in ("owner", "short") and running.get("who") in ("owner", "short")
                    and not (job.get("new") or job.get("lesson") or self.late(job) or self.late(running))
                    and all((job.get(k) or "") == (running.get(k) or "") for k in ("source", "device", "about")))

    def _pass_on(self, job: dict, text: str, timings: dict, started: float, now: Running) -> bool:
        """Tell it to the brain that is working. False = it has to wait like every other question."""
        if command(text, self.lang) or self.lang.NEW_PHRASE.match(text):
            return False
        now.follow_ups.wait()
        if self._waiting or now.answer is None:
            return False
        job_id, before = job["id"], now.answer
        prompt = self._with_notes(job, job["who"], text, follow_up=True)
        reader = Reader(self.jobs, self.voice, job_id, before.reader.play)
        with now.lock:   # what the brain says from here on is for this job
            if passed := now.follow_ups.offer(prompt):
                now.answer = Answer(reader, job_id, timings, started)
                now.asked.append(text)
        if not passed:
            reader.finish()
            return False
        try:
            self.jobs.update(job_id, status="thinking", parts=[], tries=job.get("tries", 0) + 1)
            if self.follow_up_reply:
                reader.say(self.lang.PASSED_ON)
            log.info("job %s passed on to the brain, which works on %s", job_id, before.job_id)
        except Exception:
            log.exception("job %s: passed on, but not noted", job_id)
        finally:
            self._end_early(before, job_id)
        return True

    def _end_early(self, answer: Answer, goes_on_in: str) -> None:
        """The answer before ends with what has been said so far. Never leave it open: the box would wait for more."""
        answer.timings["brain"] = round(time.monotonic() - answer.asked, 1)
        audio = None
        try:
            audio = answer.reader.finish()
        except Exception:
            log.exception("job %s: could not put its answer together", answer.job_id)
        self.jobs.update(answer.job_id, status="done", answer=" ".join(answer.said), audio=audio and audio.name,
                         timings=answer.timings, **({} if answer.said else {"answered_in": goes_on_in}))

    def _nothing_said(self, job_id: str) -> Spoken:
        self.jobs.update(job_id, empty=True)
        return Spoken(self.owner.not_understood)

    def idle_s(self) -> float:
        """Seconds since the last question was finished, 0 while one is running or waiting, or a voice is being learned."""
        return 0.0 if self.open_questions() or self.lesson.running(self.lesson.source or "") else time.monotonic() - self._last

    def open_questions(self) -> int:
        return self.queue.unfinished_tasks + (self.late_queue.unfinished_tasks if self.late_queue is not None else 0)

    # ------------------------------------------------------------------ worker

    def start(self) -> None:
        threading.Thread(target=self.work, daemon=True).start()
        if self.late_queue is not None:
            threading.Thread(target=self.work, args=(self.late_queue,), daemon=True).start()
        for job in self.jobs.all():
            if is_done(job):
                continue
            if job.get("tries", 0) >= MAX_TRIES:
                log.error("job %s: the server did not survive it %d times, giving up", job["id"], job["tries"])
                self.jobs.update(job["id"], status="error", error=self.lang.FAILED)
                continue
            log.info("requeue %s", job["id"])
            self.jobs.update(job["id"], status="queued")   # it starts over: what has been voiced is not to be announced
            self._put(job["id"], job)

    def work(self, source: Optional["queue.Queue[str]"] = None) -> None:
        source = source or self.queue
        self._apart.on = source is self.late_queue
        following: Optional[str] = None   # taken from the queue while gathering, but not part of it
        while True:
            job_id, following = following or source.get(), None
            ids = [job_id]
            started = time.monotonic()
            try:
                following = self._gather(ids, source)
                self._waiting.difference_update(ids)
                for i in ids:   # before anything else: also a recording that brings down the speech recognition counts
                    if (job := self.jobs.load(i)) and not is_done(job):
                        self.jobs.update(i, tries=job.get("tries", 0) + 1)
                if len(ids) == 1 and not self.late(self.jobs.load(job_id)):
                    self.process(job_id)
                else:
                    self._apart.known = None
                    self.process_late(ids)
                    if len(ids) > 1 and not any((self.jobs.load(i) or {}).get("status") == "error" for i in ids):
                        self.took(len(ids), (self._apart.known or time.monotonic()) - started)
            except Exception:   # e.g. disk full while saving: the only worker must not die of it
                log.exception("job %s: processing aborted", job_id)
                for i in ids:
                    try:
                        if not is_done(self.jobs.load(i) or {}):
                            self.jobs.update(i, status="error", error=self.lang.FAILED)
                    except Exception:
                        log.exception("job %s: could not save the error", i)
            finally:
                self._last = time.monotonic()
                self._waiting.difference_update(ids)   # also if gathering failed
                for _ in ids:
                    source.task_done()

    # ------------------------------------------------------------------ recordings that were sent late

    @staticmethod
    def late(job: Optional[dict]) -> bool:
        """It waited on the box. Counted until it arrived: waiting here for other questions is not being offline."""
        at = (job or {}).get("recorded_at")
        return bool(at) and datetime.fromisoformat(job["created"]).timestamp() - at >= LATE_AFTER_S

    def _gather(self, ids: list[str], source: "queue.Queue[str]") -> Optional[str]:
        """Adds what else the same box is sending late. Ends at once when somebody asks who is waiting for the answer: returned."""
        first = self.jobs.load(ids[0])
        if not self.late(first) or is_done(first):
            return None
        end = time.monotonic() + GATHER_MAX_S
        while (left := min(GATHER_S, end - time.monotonic())) > 0:
            try:
                job_id = source.get(timeout=left)
            except queue.Empty:
                return None
            job = self.jobs.load(job_id)
            if not self.late(job) or any(job.get(k) != first.get(k) for k in ("source", "device")):
                return job_id
            ids.append(job_id)
        return None

    def process_late(self, ids: list[str]) -> None:
        """The owner's questions together, in one answer that belongs to the first of them. Commands and other voices on their own.
        What could not be understood is only mentioned: as an answer of its own it would hold up the others on the box."""
        waiting = sorted((j for j in map(self.jobs.load, ids) if j and not is_done(j)), key=lambda j: j["recorded_at"])
        asked: list[dict] = []
        missed: list[dict] = []
        for job in waiting:
            kind = self._sort(job["id"])
            job = self.jobs.load(job["id"])
            if kind == "alone":   # e.g. "new conversation": what was said before still belongs to the old one
                self._answer_together(asked, missed)
                asked, missed = [], []
                self.process(job["id"])
            elif kind == "other":
                self.process(job["id"])
            else:
                (asked if kind == "asked" else missed).append(job)
        self._answer_together(asked, missed)

    def _sort(self, job_id: str) -> str:
        who = self.voices.classify(job_id)
        job = self.jobs.load(job_id)
        if who in ("reject", "unclear"):
            return "alone" if (job.get("speaker") or {}).get("not_learned") else "missed"
        if job.get("lesson") or job.get("new") or job.get("about"):
            return "alone"
        profile = self.kids if who == "kids" else self.owner
        try:
            text = self._words(job, profile, dict(job.get("timings") or {}))
        except Exception:
            log.exception("job %s: not transcribed", job_id)
            return "missed"
        if not text:
            return "missed"
        if profile.foreign:
            return "other"
        return "alone" if self._dictation(job, text) is not None or command(text, self.lang) or self.lang.NEW_PHRASE.match(text) else "asked"

    def _answer_together(self, asked: list[dict], missed: list[dict]) -> None:
        if not asked and not missed:
            return
        for job in missed:
            if job["who"] in FOREIGN and self.kids.brain_ready():
                self.jobs.drop_recording(job["id"])   # could be a child
            self._keep_cut(job)
        first, *others = [*asked, *missed]
        try:
            if asked:
                self.process(first["id"], asked[1:], missed)
            else:
                self._fixed(first["id"], self._missed_recordings(missed), dict(first.get("timings") or {}))
        finally:
            for job in others:   # the box passes over them: done, and nothing to say
                self.jobs.update(job["id"], status="done", answer="", answered_in=first["id"])
        log.info("job %s answers %d recordings sent late, %d not understood", first["id"], len(others) + 1, len(missed))

    def _missed_recordings(self, missed: list[dict]) -> str:
        return self.lang.missed_recordings([self._recorded(j) for j in missed], datetime.now().astimezone().date())

    @staticmethod
    def _recorded(job: dict) -> datetime:
        return datetime.fromtimestamp(job["recorded_at"], timezone.utc).astimezone()

    # ------------------------------------------------------------------ one question

    def process(self, job_id: str, more: Sequence[dict] = (), missed: Sequence[dict] = ()) -> None:
        """`more`: further questions, sent late, for the same answer. `missed`: recordings to mention at its end."""
        job = self.jobs.load(job_id)
        if not job or is_done(job):
            return
        now, apart = Running(job), getattr(self._apart, "on", False)
        if not apart:   # nothing is added to what was sent late
            self._running = now
        try:
            self._process(job, now, more, missed, apart)
        finally:
            now.follow_ups.close()
            if not apart:
                self._running = None

    def _wait_for_a_gap(self) -> None:
        """Until nobody is talking. The copy of the conversation is made then, or half a question would be in it."""
        end = time.monotonic() + GAP_MAX_S
        while self.queue.unfinished_tasks and time.monotonic() < end:
            time.sleep(0.1)

    def _process(self, job: dict, now: Running, more: Sequence[dict], missed: Sequence[dict], apart: bool) -> None:
        job_id = job["id"]
        started = time.monotonic()
        entry = play = None
        finished = False   # its reader is
        timings: dict = {}
        profile = self.owner
        try:
            who = self.voices.classify(job_id)
            job = now.job = self.jobs.load(job_id)
            timings = dict(job.get("timings") or {})
            if who in ("reject", "unclear"):
                return self._refuse(job, who, timings)
            if who == "kids" and job.get("about"):   # only the owner's business
                return self._refuse(job, who, timings)
            if who == "kids":
                profile = self.kids
                self._keep_cut(job)   # a child interrupted the owner's answer: the owner's next question gets the note
            text = self._words(job, profile, timings)
            if not text and not job.get("lesson"):
                if profile.foreign:
                    return self._fixed(job_id, profile.not_understood, timings)
                raise self._nothing_said(job_id)
            if job.get("lesson") and not profile.foreign:
                return self._lesson(job, text, timings)
            if not profile.foreign and self._dictated(job, text, timings):
                return
            if job.get("about"):
                profile, play = self._about(job["about"])
            fresh, wish = bool(job.get("new")), command(text, self.lang)
            if profile.foreign and wish != "new":
                wish = None   # the rest is only for the owner
            if wish == "learn":
                return self._start_lesson(job, who, timings)
            if wish in ("kids_on", "kids_off", "kids_state"):
                return self._fixed(job_id, self._kids_mode(wish, who), timings)
            if wish in BOX and not job.get("about") and (job.get("source") == "box" or able(job, BOX[wish])):   # everywhere else the brain answers
                return self._box_does(job, wish, who, timings)
            if not (profile.foreign or wish or job.get("about")) and (to := other_server(text, job.get("servers") or [], self.lang)):
                return self._other_server(job, to, who, timings)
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
            # There is one voice: a word said right now took seven seconds while it was busy with a long answer nobody waits for
            reader = Reader(self.jobs, self.voice, job_id, play, wait=self._wait_for_a_gap if apart else None)
            now.answer = Answer(reader, job_id, timings, started)

            def say(piece: str) -> None:   # interim updates are voiced (and shown) while the brain works on
                shown = (PLAY.sub("♪", piece) if play else piece).strip()
                with now.lock:
                    to = now.answer
                    to.said.append(shown)
                    now.said.append(shown)
                    self.jobs.update(to.job_id, answer=" ".join(to.said))
                    to.reader.say(piece)

            if more:
                text = "\n".join([text, *(j["transcript"] for j in more)])
                prompt = self._late_questions([job, *more])
            else:
                prompt = text if profile.foreign else self._with_notes(job, who, text)
            if profile.diary:
                entry = profile.diary.question(text)
            now.asked.append(text)
            if apart and not profile.foreign:
                self._wait_for_a_gap()
            acts = not (profile.foreign or apart)   # the wishes belong to whoever is talking right now
            if acts:
                self.wishes.open(job, who, bool(more) or self.late(job))
            since, notes = profile.memory.mark(), profile.memory.meanwhile()
            if notes and not fresh:
                prompt = self.lang.meanwhile_note(self.owner.called, notes) + "\n" + prompt
            session = self._ask(profile, prompt, fresh, say, None if apart else now.follow_ups)
            now.follow_ups.close()   # from here on it stays the same answer
            todo = self.wishes.close() if acts else None
            if missed:
                say(self._missed_recordings(missed))
            job_id, timings, started = now.answer.job_id, now.answer.timings, now.answer.started
            answer = " ".join(now.answer.said)
            if entry is not None:
                if not answer.strip():
                    raise RuntimeError("empty answer")
                profile.diary.answer(entry, answer)
                entry = None
            profile.memory.remember("\n".join(now.asked), " ".join(now.said), session, since, len(notes))
            if job.get("about"):
                self.voices.talked_at = time.time()
            timings["brain"] = round(time.monotonic() - now.answer.asked, 1)
            self.jobs.update(job_id, status="speaking", answer=answer, timings=timings,
                             **({} if profile.foreign else {"session_id": session}),
                             **({"older": older} if (older := getattr(profile.memory, "older", "")) else {}))
            t = self._apart.known = time.monotonic()
            done = now.answer.reader
            if not answer.strip():
                done.say(self.lang.FINISHED)
            finished = True
            audio = done.finish()
            if audio is None:
                raise RuntimeError("nothing could be voiced")
            if not profile.foreign:
                timings["tts"] = round(time.monotonic() - t, 1)   # what was still left to voice at the end
                if done.first_audio:
                    timings["first_audio"] = round(done.first_audio - started, 1)
            self.jobs.update(job_id, status="done", audio=audio.name, timings=timings, **({"do": todo} if todo else {}))
            log.info("job %s done (%s) %s", job_id, profile.name, timings)
        except Exception as e:
            now.follow_ups.close()
            if not apart:
                self.wishes.close()
            with now.lock:
                answer = now.answer
            if answer:
                job_id, timings = answer.job_id, answer.timings
            if isinstance(e, Spoken):
                log.info("job %s: %s", job_id, e)
            else:
                log.exception("job %s failed (%s)", job_id, profile.name)
            if entry is not None:
                profile.diary.answer(entry, (" ".join(now.said) + f" {self.lang.CUT_OFF}").strip())
            if answer is None and not profile.foreign:   # failed before the brain was asked: pass the note on
                self._keep_cut(job)
            self._report(job_id, profile, e, None if finished or not answer else answer.reader, bool(answer and answer.said),
                         timings, self._missed_recordings(missed) if missed else "")

    def _about(self, about: str) -> tuple[Profile, object]:
        """The owner in a conversation of its own, started in an app: with its memory, and told what it is about. And what
        plays the sounds of the app."""
        try:
            topic = self.topic(about)
        except LookupError as e:
            raise Spoken(str(e.args[0]) if e.args else self.owner.failed)
        return replace(self.owner, memory=topic.memory, instructions=self.owner.instructions + topic.instructions + "\n"), topic.play

    def hear(self, recording: Path) -> str:
        with self._ears:
            return self.stt.transcribe(recording, self.lang.CODE)

    def _listen(self, job: dict) -> str:
        text = self.hear(self.jobs.dir(job["id"]) / job["input"])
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

    def _ask(self, profile: Profile, prompt: str, fresh: bool, say, follow_ups: Optional[FollowUps]) -> Optional[str]:
        """Returns the session to go on with. Without `follow_ups` in a copy of the session: somebody else may go on with it."""
        turn = Turn(prompt, profile.instructions, None if fresh else profile.memory.session(),
                    self.lang.CONVERSATION_TITLE.format(now=datetime.now()), () if fresh else profile.memory.history(),
                    follow_ups if self.follow_ups and not profile.foreign else None,
                    follow_ups is None and profile.brain.capabilities.forks)
        try:
            return self._run(profile, turn, say)
        except BrainError as e:
            if e.kind != "session_lost" or turn.session is None:
                raise
            log.warning("session %s is gone, starting a new conversation", turn.session)
            return self._run(profile, replace(turn, session=None, history=()), say)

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
        self.jobs.update(job_id, status="done", answer=answer, audio=audio.name, timings=timings, fixed=True)

    def _dictation(self, job: dict, text: str) -> Optional[str]:
        """What somebody wants to have written: "Dictate Dear Anna, ...". Only from a program that can insert it, or from a box
        that can show the dictations."""
        if not (job.get("inserts") or (job.get("source") == "box" and (job.get("can") or 0) >= 4)) or not job.get("input") or job.get("about"):
            return None
        m = self.lang.DICTATE.match(text)
        return text[m.end():] if m else None

    def _dictated(self, job: dict, text: str, timings: dict) -> bool:
        """It is no question: the brain corrects it, the conversation does not know of it, and the recording goes. The text is
        only where all dictations are, which are deleted after some days."""
        if (said := self._dictation(job, text)) is None:
            return False
        if not said:
            self._fixed(job["id"], self.lang.DICTATE_EMPTY, timings)
            return True
        self.jobs.drop_recording(job["id"])
        said, to = self._addressed(text, said)
        to = to or job.get("to") or ""   # chosen in the app, but what is said comes first
        if not said:
            self._fixed(job["id"], self.lang.DICTATE_EMPTY, timings)
            return True
        said, enter = without_enter(said, getattr(self.lang, "ENTER", None))
        said, t = said[0].upper() + said[1:], time.monotonic()
        if job.get("inserts") != "literal":
            goes = not job.get("inserts") or to not in ("", job.get("device") or "")   # otherwise the app puts it in itself
            said, change = self.correct(said, (lambda: self.cursors.look(job.get("device") or "", to)) if goes and not self.late(job) else None)
            if change:
                return self._changed(job, said, change, to, timings)
        timings["correct"] = round(time.monotonic() - t, 1)
        self.texts.add(said, job["id"], job.get("device") or job.get("source") or "")
        device = job.get("device") or ""
        if job.get("inserts") and to in ("", device):
            self.jobs.update(job["id"], status="done", transcript="", answer="", dictated=True, enter=enter, timings=timings)
            return True
        # The box has no cursor, or it is for another computer. What was recorded an hour ago is not written into what is open now
        late, only = self.late(job), to or self.cursors.chosen(device)
        there = not late and self.cursors.insert(job["id"], said, device, enter, to)
        self.jobs.update(job["id"], transcript="")
        absent = not (there or late) and only and only not in self.cursors.names(device)
        self._fixed(job["id"], self.lang.DICTATE_INSERTED if there else self.lang.DICTATE_ABSENT.format(name=shown(only)) if absent
                    else self.lang.DICTATE_KEPT, timings)
        return True

    def _changed(self, job: dict, text: str, change: str, to: str, timings: dict) -> bool:
        """It was about what stands there already."""
        if text:
            self.texts.add(text, job["id"], job.get("device") or job.get("source") or "")
        there = change != "failed" and self.cursors.insert(job["id"], text, job.get("device") or "", False, to, change)
        self.jobs.update(job["id"], transcript="")
        self._fixed(job["id"], self.done_with_it(change, bool(there)), timings)
        return True

    def done_with_it(self, change: str, there: bool) -> str:
        """A language may lack these three."""
        name, instead = ("DICTATE_UNCHANGED", "DICTATE_KEPT") if not there else \
            ("DICTATE_DELETED", "DICTATE_INSERTED") if change == "delete" else ("DICTATE_CHANGED", "DICTATE_INSERTED")
        return getattr(self.lang, name, getattr(self.lang, instead))

    def _addressed(self, text: str, said: str) -> tuple[str, str]:
        """"Dictate to Windows: Dear Anna": the text and the computer. "Dictate: On Windows this works" is only text: then the
        name follows a pause, and there is none after it."""
        if p := getattr(self.lang, "DICTATE_TO", None):   # it knows what the apps call themselves, here are those with a name of their own
            if own := [re.escape(n) for n in sorted(self.cursors.names(), key=len, reverse=True) if n not in ("mac", "windows", "linux")]:
                p = re.compile(p.pattern.replace("(?P<to>", f"(?P<to>{'|'.join(own)}|"), p.flags)
        m = p.match(said) if p else None
        pause = not text[:len(text) - len(said)].rstrip(" ")[-1:].isalnum()
        if not m or (pause and not m[0].rstrip(" ")[-1:] in ":,.;!–-"):
            return said, ""
        return said[m.end():], m["to"].lower()

    def _box_does(self, job: dict, wish: str, who: str, timings: dict) -> None:
        """The box acts after it has read this out. Never on a recording that had to wait: nobody expects it any more."""
        if self.late(job):
            return self._fixed(job["id"], self.lang.DO_LATE, timings)
        if not able(job, BOX[wish]):
            return self._fixed(job["id"], self.lang.DO_UPDATE, timings)
        if wish == "do_meeting" and who == "short":   # not checked
            return self._fixed(job["id"], self.lang.TOO_SHORT, timings)
        self.jobs.update(job["id"], do=BOX[wish])
        self._fixed(job["id"], self.lang.DO[wish], timings)

    def _other_server(self, job: dict, to: dict, who: str, timings: dict) -> None:
        late = self.late(job)
        if late or to["on"] or who == "short":
            return self._fixed(job["id"], self.lang.DO_LATE if late else self.lang.SERVER_ALREADY.format(name=to["name"]) if to["on"]
                               else self.lang.TOO_SHORT, timings)
        self.jobs.update(job["id"], do=f"server.{to['id']}")
        self._fixed(job["id"], self.lang.SERVER_CHANGE.format(name=to["name"]), timings)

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
                timings: dict, also: str = "") -> None:
        """Say what went wrong in one plain sentence. Details go to the log, and to job.json only for the owner: they
        can contain paths or account data."""
        message, audio = f"{self.spoken_error(profile, e)} {also}".strip(), None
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

    def _with_notes(self, job: dict, who: str, text: str, follow_up: bool = False) -> str:
        notes = [self.lang.follow_up_note(self.owner.called)] if follow_up else []
        waiting = None if follow_up else self.interruptions.take()   # an earlier interruption whose recording had failed
        if missed := self._missed(job.get("cut"), job.get("about")) or self._missed(waiting, job.get("about")):
            notes.append(self.lang.interrupted_note(self.owner.called, missed))
        if self.late(job):
            notes.append(self.lang.late_note(self.owner.called, self._recorded(job), datetime.now().astimezone().date()))
        if who == "short" and self.voices.mode == "on":
            notes.insert(0, self.lang.UNVERIFIED)
        return "\n".join([*notes, text])

    def _late_questions(self, asked: list[dict]) -> str:
        notes = []
        cuts = [self._missed(self.interruptions.take()), *(self._missed(j.get("cut")) for j in asked)]
        if cut := next(filter(None, reversed(cuts)), ""):
            notes.append(self.lang.interrupted_note(self.owner.called, cut))
        unchecked = self.voices.mode == "on"
        questions = [(self._recorded(j), (self.lang.UNVERIFIED + " " if unchecked and j["who"] == "short" else "") + j["transcript"])
                     for j in asked]
        return "\n".join([*notes, self.lang.late_questions(self.owner.called, questions, datetime.now().astimezone().date())])

    def _missed(self, cut: Optional[dict], about: Optional[str] = None) -> str:
        """The part of an interrupted answer that was not heard."""
        old = self.jobs.load((cut or {}).get("job") or "") if cut else None
        if not old or old.get("who") in FOREIGN or old.get("about") != about:   # not this conversation
            return ""
        missed = " ".join(t.strip() for t in (old.get("part_texts") or [])[int(cut.get("heard") or 0):] if t.strip())
        return missed[:1500] + " …" if len(missed) > 1500 else missed

    def _keep_cut(self, job: dict) -> None:
        cut = job.get("cut")
        if cut and (self.jobs.load(cut.get("job") or "") or {}).get("who") not in FOREIGN:
            self.interruptions.keep(cut)
