"""Puts everything together from the settings. The only place that knows all parts."""
from __future__ import annotations

import logging
import threading
from contextlib import closing
from pathlib import Path

from . import apps, registry, restart
from .arrivals import Arrivals
from .box import Box, settings_for_box
from .contracts import BrainError, Say, Turn, usage_shape
from .conversation import HistoryMemory, Interruptions, SessionMemory, Summaries, conversations
from .cursors import Cursors
from .dictation import KEEP_DAYS, Dictation, Texts
from .jobs import Jobs
from .lesson import Lesson
from .lexicon import Lexicon
from .pipeline import Pipeline
from .profiles import Diary, KidsSwitch, Profile
from .settings import BRAIN, KIDS_BRAIN, ROOT, Settings
from .speech import Voice
from .targets import Targets
from .voices import FOREIGN, VoiceCheck
from .words import WordList

log = logging.getLogger("kiste")

APP_IDLE_MIN = 12 * 60   # a conversation about something, e.g. a meeting: it goes on later the same day
MOST_JOBS = 600   # so far back the older conversations go
KIDS_IDLE_MIN = 10   # questions within this time belong to the same conversation
KIDS_TURNS = 30     # so many of them are remembered: with fewer the same riddles come again


class Server:
    def __init__(self, settings: Settings):
        s = self.settings = settings
        self.token = s.str("token")
        self.port = s.int("port", 10041)   # for `kiste serve`
        self.lang = registry.language(s)
        self.jobs = Jobs(s.data / "jobs")
        self.stt = registry.load("stt", s.str("stt", "parakeet"), s).instance
        self.voice = self._voice()
        self.kids_switch = KidsSwitch(s.data / "kids-mode.json", s.on("kids.enabled", False))
        self.owner = self._owner()
        self.kids = self._kids()
        self.voices = VoiceCheck(
            self.jobs, s.data / "voices.json", self._voice_check(), s.float("speaker.min", 0.4),
            s.float("speaker.short_reply_min", 10), self.owner.memory, self.kids.brain_ready, KIDS_IDLE_MIN)
        self.voices.lesson = Lesson(self.lang, self.voices.owner_min, self._voice_learned)
        self.pipeline = Pipeline(self.jobs, self.stt, self.voice, self.lang, self.voices, self.owner, self.kids,
                                 Interruptions(s.data / "pending-cut.json"), self.voices.lesson, self._switch_kids, self._topic,
                                 s.on("owner.follow_ups", True), s.on("owner.follow_up_reply", True))
        self.arrivals = Arrivals(self.jobs, self.voice, self.lang, s.data / "late-times.json", self.pipeline.late)
        self.pipeline.took = self.arrivals.learn
        self.targets = Targets(s.extensions / "targets")
        self.dictation = Dictation(self.pipeline.hear, self._quick() if s.on("dictation.correct", True) else None,
                                   WordList(s.config / "words.txt"), getattr(self.lang, "ENTER", None), self.targets.writing,
                                   s.on("dictation.change", True))
        self.texts = Texts(s.data / "dictations", s.float("dictation.keep_days", KEEP_DAYS))
        self.cursors = Cursors(s.data / "cursors.json")
        self.pipeline.correct, self.pipeline.texts, self.pipeline.cursors = self.dictation.correct, self.texts, self.cursors
        self.summaries = Summaries(s.data / "conversations.json", self._sum_up if s.on("owner.summaries", True) and self._quick(self.owner.brain) else None,
                                   self.conversations)   # not those of the kids: they may have a brain of their own because nothing shall leave the house
        self._memories: dict[Path, object] = {}
        self.apps = apps.load(self._host)
        self.box = Box(s.data, s.path("firmware_dir", s.root / "box/dist"),
                       {k.lower().replace(":", ""): v for k, v in s.table("access_points").items()}, settings_for_box(s))
        if unknown := s.unknown():
            log.warning("%s: nobody knows these settings: %s", s.file, ", ".join(unknown))

    def _voice(self) -> Voice:
        s, name = self.settings, self.settings.str("tts", "piper")
        tts = registry.load("tts", name, s).instance
        fallback = None if name == "piper" else registry.load("tts", "piper", s).instance
        return Voice(tts, self.lang, Lexicon(self.lang.PRONUNCIATION, s.config / "pronunciation.txt"), fallback,
                     s.on("voice.numbers_as_words", True), s.float("voice.pitch", 1.0))

    def _memory(self, brain, file, idle_min):
        return SessionMemory(file, idle_min) if brain.capabilities.sessions else HistoryMemory(idle_min)

    def _talk_only(self, brain) -> str:
        return "" if brain.capabilities.tools or brain.capabilities.web else self.lang.TALK_ONLY

    def _owner(self) -> Profile:
        s = self.settings
        brain = registry.load("brain", s.str("brain", BRAIN), s).instance
        name = s.str("owner.name") or self.lang.SOMEONE
        return Profile("owner", brain, self._instructions(brain, name), name,
                       self._memory(brain, s.data / "state.json", s.int("owner.session_idle_min", 30)),
                       self.lang.FAILED, self.lang.NOT_UNDERSTOOD)

    def _instructions(self, brain, name: str) -> str:
        s = self.settings
        parts = [self.lang.owner_prompt(name, brain.capabilities.tools), self._talk_only(brain)]
        if brain.capabilities.tools:
            parts.append(self.lang.about_the_kiste(name, ROOT))
        if self.kids_switch.on() and brain.capabilities.tools:
            parts.append(self.lang.diary_hint(name, s.data / "kids"))
        parts.append(s.text("owner.instructions"))
        return "\n".join(filter(None, parts)) + "\n"

    def _switch_kids(self, on: bool) -> None:
        self.kids_switch.turn(on)
        self.kids.enabled = on
        self.owner.instructions = self._instructions(self.owner.brain, self.owner.called)   # where the diary is
        log.info("kids mode switched %s by voice", "on" if on else "off")

    def _kids(self) -> Profile:
        s = self.settings
        brain = registry.load("brain", s.str("kids.brain", KIDS_BRAIN), s).instance
        if not brain.capabilities.isolated:
            raise ValueError("the kids mode needs an isolated brain (Capabilities.isolated), see contracts.py")
        diary = Diary(s.data / "kids", s.int("kids.limit", 30), s.int("kids.keep_days", 30))
        prompt = "\n".join(filter(None, [self.lang.KIDS_PROMPT, self._talk_only(brain), s.text("kids.instructions")]))
        return Profile("kids", brain, prompt, "", HistoryMemory(KIDS_IDLE_MIN, KIDS_TURNS), self.lang.KIDS_FAILED,
                       self.lang.KIDS_NOT_UNDERSTOOD, foreign=True, diary=diary,
                       enabled=self.kids_switch.on())

    # ------------------------------------------------------------------ apps, see kiste/apps

    def _host(self, name: str) -> apps.Host:
        s, brain = self.settings, self.owner.brain
        return apps.Host(
            data=s.data / name, root=ROOT, models=s.models, language=self.lang.CODE, owner=s.str("owner.name"),
            acts=brain.capabilities.tools, transcribe=lambda path: self.stt.transcribe(path, self.lang.CODE),
            voiceprint=self._voiceprint, like_owner=self._like_owner, owner_min=self.voices.owner_min,
            busy=lambda: self.pipeline.idle_s() == 0, think=self._think if self._reader() else None,
            memory=self._app_memory)

    def _topic(self, about: str) -> apps.Topic:
        name, _, key = about.partition(":")
        if name not in self.apps:
            raise LookupError(self.lang.FAILED)
        return self.apps[name].topic(key)

    def _app_memory(self, file: Path):
        if file not in self._memories:   # one that lives in RAM has to be the same for every question
            self._memories[file] = self._memory(self.owner.brain, file, APP_IDLE_MIN)
        return self._memories[file]

    def _reader(self, brain=None):
        """The brain without its tools. One that has none anyway is asked as always."""
        brain = brain or self.owner.brain
        can = brain.capabilities
        return getattr(brain, "read", None) or (None if can.tools or can.web else brain.ask)

    def conversations(self, kids: bool = False) -> list[dict]:
        profile = self.kids if kids else self.owner
        return conversations(self.jobs.recent("", MOST_JOBS), profile.brain.capabilities.sessions, profile.memory.idle_min, kids)

    def _sum_up(self, instructions: str, text: str) -> str:
        if not self.owner.could_run():
            raise BrainError("failed", "the brain is not set up")
        with closing(self._quick(self.owner.brain)(instructions, lambda: (text, 30.0))) as events:
            return " ".join(e.text for e in events if isinstance(e, Say))

    def _quick(self, brain=None):
        """The brain for a short text somebody waits for, see `quick` in contracts.py. None = it cannot promise to do nothing else."""
        brain = brain or self._corrector()
        reader = self._reader(brain)

        def as_always(instructions, text):
            yield from reader(Turn(text()[0], instructions))
        return getattr(brain, "quick", None) or (as_always if reader else None)

    def _corrector(self):
        """Who corrects what was dictated: the brain that answers, or another one, such as a small model on this computer."""
        s = self.settings
        own, model, url = s.str("dictation.brain"), s.str("dictation.model"), s.str("dictation.url")
        key = s.str("dictation.key")
        if not (own or model or url):
            return self.owner.brain
        name = own or s.str("brain", BRAIN)
        section = name.replace("-", "_")
        other = {f"{section}.{k}": v for k, v in (("model", model), ("url", url), ("key", key)) if v}
        if url and not key:   # the key belongs to the other address
            other[f"{section}.key"] = ""
        brain = registry.load("brain", name, s.instead(other)).instance
        if not getattr(brain, "ready", lambda: True)():
            log.error("dictation.brain = %r is not set up: dictated text stays as it was heard", name)
        return brain

    def _think(self, instructions: str, text: str) -> str:
        if not self.owner.could_run():
            raise BrainError("failed", "the brain is not set up")
        return "\n".join(e.text for e in self._reader()(Turn(text, instructions)) if isinstance(e, Say))

    @staticmethod
    def _voiceprint(samples):
        import speaker
        return speaker.embed(samples)

    @staticmethod
    def _like_owner(voiceprint):
        import speaker
        try:
            learned = speaker.load_profile() or {}
        except (OSError, ValueError, KeyError, AttributeError):
            return None
        return max((float(voiceprint @ c) for c in learned.values()), default=None)

    def _voice_check(self) -> str:
        """Not set: on as soon as a voice was learned by voice."""
        mode = self.settings.str("speaker.check").lower()
        if not mode:
            import speaker
            return "on" if speaker.check_wanted() else "off"
        if mode not in ("off", "log", "on"):   # a typing mistake must not let every voice in
            raise ValueError(f"speaker.check = {mode!r}, expected off, log or on")
        return mode

    def _voice_learned(self) -> bool:
        if not self.settings.str("speaker.check"):
            self.voices.switch_on()
        return self.voices.mode == "on"

    # ------------------------------------------------------------------

    def start(self) -> None:
        if not self.token:
            log.error("the token is not set (KISTE_TOKEN in .env): every request will be refused")
        self.jobs.folder.mkdir(parents=True, exist_ok=True)
        restart.flag(self.settings).unlink(missing_ok=True)   # this is the restart it asked for
        self.pipeline.start()
        for app in self.apps.values():
            app.start()
        for target, args in ((self.load_models, ()), (self.box.ping_loop, ()), (restart.watch, (self,)),
                             (self.texts.purge_loop, ()), (self.summaries.loop, ()), (self.kids.diary.purge_loop, (self.jobs.folder, FOREIGN))):
            threading.Thread(target=target, args=args, daemon=True).start()
        if not self.owner.brain_ready():
            log.error("the brain is not set up, see the head of kiste/adapters/brain/")
        log.info("kids mode: %s", "on" if self.kids.brain_ready() else "off")

    def load_models(self) -> None:
        """Right after the start, otherwise the first question waits for them."""
        for part in (self.stt, self.voice.tts, self.voice.fallback):
            try:   # one by one: a missing fallback voice must not keep the others from loading
                if hasattr(part, "load"):
                    part.load()
            except Exception as e:
                log.error("%s does not load: %s", type(part).__name__, e)
        if self.voices.active:
            try:
                import speaker
                speaker.extractor()
                if self.voices.mode == "on" and not speaker.PROFILE.exists():
                    log.error("speaker.check is on, but no voice is learned yet: every recording is refused. "
                              "Say: %s", self.lang.LEARN_VOICE_EXAMPLE)
            except Exception:
                log.exception("the voice check does not load")
        log.info("models loaded")

    def usage(self, refresh: bool = False) -> dict:
        brain = self.owner.brain
        if hasattr(brain, "usage"):
            return brain.usage(refresh)
        name = getattr(brain, "model", "") or type(brain).__name__
        return usage_shape(name.lower(), name, name.lower(), error=self.lang.NO_QUOTA)
