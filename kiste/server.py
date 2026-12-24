"""Puts everything together from the settings. The only place that knows all parts."""
from __future__ import annotations

import logging
import threading

from . import registry, restart
from .box import Box
from .contracts import usage_shape
from .conversation import HistoryMemory, Interruptions, SessionMemory
from .jobs import Jobs
from .lesson import Lesson
from .lexicon import Lexicon
from .meetings import Meetings
from .pipeline import Pipeline
from .profiles import Diary, KidsSwitch, Profile
from .settings import ROOT, Settings
from .speech import Voice
from .transcript import Transcripts
from .voices import FOREIGN, VoiceCheck

log = logging.getLogger("kiste")

KIDS_IDLE_MIN = 10   # questions within this time belong to the same conversation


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
                                 Interruptions(s.data / "pending-cut.json"), self.voices.lesson, self._switch_kids)
        self.meetings = Meetings(s.data)
        self.transcripts = Transcripts(
            self.meetings.folder, self.stt, self.lang.CODE, self.lang.SPEAKER, s.str("owner.name"),
            self.voices.owner_min, s.models,
            lambda: self.pipeline.idle_s() == 0)
        self.box = Box(s.data, s.path("firmware_dir", s.root / "box/dist"),
                       {k.lower().replace(":", ""): v for k, v in s.table("access_points").items()})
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
        brain = registry.load("brain", s.str("brain", "claude-code"), s).instance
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
        brain = registry.load("brain", s.str("kids.brain", "claude-container"), s).instance
        if not brain.capabilities.isolated:
            raise ValueError("the kids mode needs an isolated brain (Capabilities.isolated), see contracts.py")
        diary = Diary(s.data / "kids", s.int("kids.limit", 30), s.int("kids.keep_days", 30))
        prompt = "\n".join(filter(None, [self.lang.KIDS_PROMPT, self._talk_only(brain), s.text("kids.instructions")]))
        return Profile("kids", brain, prompt, "", HistoryMemory(KIDS_IDLE_MIN), self.lang.KIDS_FAILED,
                       self.lang.KIDS_NOT_UNDERSTOOD, foreign=True, diary=diary,
                       enabled=self.kids_switch.on())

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
        self.transcripts.start()
        for target, args in ((self.load_models, ()), (self.box.ping_loop, ()), (restart.watch, (self,)),
                             (self.kids.diary.purge_loop, (self.jobs.folder, FOREIGN))):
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
