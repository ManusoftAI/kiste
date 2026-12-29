"""All settings, from three places. The first one that knows a setting wins:

1. the environment (.env):   KISTE_PIPER_VOICE=...        secrets belong here and nowhere else
2. config/kiste.toml:        [piper]
                             voice = "..."
3. the default in the code

The name follows from the place: "piper.voice" is `voice` in the table [piper], or KISTE_PIPER_VOICE. Adapters get this
object and read their own table. `config` is a private folder next to app.py (KISTE_CONFIG = somewhere else); copy
config.example to start. It is all that makes an installation yours, besides .env and data.
"""
from __future__ import annotations

import copy
import os
import re
import tomllib
from pathlib import Path
from typing import Any, Mapping

ROOT = Path(__file__).resolve().parents[1]
WINDOWS = os.name == "nt"
PYTHON = ".venv/Scripts/python.exe" if WINDOWS else ".venv/bin/python"   # in ROOT
BRAIN, KIDS_BRAIN = "claude-code", "claude-container"   # if kiste.toml names none
# Not left in os.environ: agent programs started by the server would inherit them
SECRET = re.compile(r"KISTE_(\w+_)?(TOKEN|KEY|SECRET|PASSWORD)|VOICE_(KIDS_)?TOKEN")

# Names from the time before kiste.toml. They go on working.
OLD_NAMES = {
    "token": "VOICE_TOKEN", "data": "VOICE_DATA", "stt": "VOICE_ASR", "tts": "VOICE_TTS",
    "voice.numbers_as_words": "VOICE_NUMBERS", "voice.pitch": "VOICE_PITCH",
    "owner.session_idle_min": "VOICE_SESSION_IDLE_MIN",
    "speaker.check": "VOICE_SPEAKER", "speaker.min": "VOICE_SPEAKER_MIN",
    "speaker.short_reply_min": "VOICE_SHORT_REPLY_MIN", "speaker.model": "VOICE_SPEAKER_MODEL",
    "speaker.profile": "VOICE_SPEAKER_PROFILE",
    "kids.enabled": "VOICE_KIDS", "kids.limit": "VOICE_KIDS_LIMIT", "kids.keep_days": "VOICE_KIDS_KEEP_DAYS",
    "claude_code.folder": "VOICE_BRAIN_DIR", "claude_code.program": "VOICE_CLAUDE_BIN",
    "claude_code.model": "VOICE_CLAUDE_MODEL", "claude_code.effort": "VOICE_CLAUDE_EFFORT",
    "claude_code.timeout": "VOICE_CLAUDE_TIMEOUT",
    "claude_container.token": "VOICE_KIDS_TOKEN", "claude_container.model": "VOICE_KIDS_MODEL",
    "claude_container.image": "VOICE_KIDS_IMAGE", "claude_container.timeout": "VOICE_KIDS_TIMEOUT",
    "whisper.model": "VOICE_WHISPER_MODEL", "whisper.hints": "VOICE_WHISPER_PROMPT",
    "piper.voice": "VOICE_PIPER_VOICE", "pocket.url": "VOICE_POCKET_URL", "pocket.voice": "VOICE_POCKET_VOICE",
}


def _flat(table: Mapping[str, Any], prefix: str = "") -> dict[str, Any]:
    out = {}
    for key, value in table.items():
        name = prefix + key.replace("-", "_")
        out |= _flat(value, name + ".") if isinstance(value, dict) else {name: value}
    return out


def read_env(file: Path) -> dict[str, str]:
    """NAME=value lines, as systemd and uv read them."""
    text = file.read_text(encoding="utf-8") if file.exists() else ""
    return {k: v.strip().strip("\"'") for k, v in re.findall(r"^(?:export )?(\w+)=(.*)$", text, re.M)}


class Settings:
    def __init__(self, env: Mapping[str, str], root: Path = ROOT):
        self.env = dict(env)
        self.root = root
        self.config = Path(self.env.get("KISTE_CONFIG") or root / "config").expanduser()
        self.file = self.config / "kiste.toml"
        try:
            self._toml = _flat(tomllib.loads(self.file.read_text(encoding="utf-8")))
        except FileNotFoundError:
            self._toml = {}
        except tomllib.TOMLDecodeError as e:
            raise ValueError(f"{self.file}: {e}") from None
        self._asked: set[str] = set()
        self.data = self.path("data", root / "data")
        self.models = root / "models"
        self.extensions = self.path("extensions", root / "extensions")   # your own adapters, see registry.py

    @classmethod
    def from_environment(cls) -> "Settings":
        settings = cls(os.environ)
        for key in [k for k in os.environ if SECRET.fullmatch(k)]:
            del os.environ[key]
        return settings

    def get(self, key: str) -> Any:
        """The value as it was written, None if it is not set."""
        self._asked.add(key)
        for name in ("KISTE_" + key.upper().replace(".", "_"), OLD_NAMES.get(key)):
            if name in self.env:
                return self.env[name]
        return self._toml.get(key)

    def str(self, key: str, default: str = "") -> str:
        value = self.get(key)
        if isinstance(value, bool):
            return "on" if value else "off"
        return default if value is None else str(value)

    def int(self, key: str, default: int) -> int:
        value = self.get(key)
        return default if value is None else int(value)

    def float(self, key: str, default: float) -> float:
        value = self.get(key)
        return default if value is None else float(value)

    def on(self, key: str, default: bool) -> bool:
        value = self.str(key).lower()
        return value not in ("off", "0", "false", "no") if value else default

    def path(self, key: str, default: Path) -> Path:
        """Relative paths count from the folder of app.py."""
        value = self.str(key)
        return self.root / Path(value).expanduser() if value else Path(default)

    def table(self, name: str) -> dict[str, str]:
        """A table with free keys, such as [access_points]."""
        found = {k: v for k, v in self._toml.items() if k.startswith(name + ".")}
        self._asked |= set(found)
        return {k.removeprefix(name + "."): str(v) for k, v in found.items()}

    def text(self, key: str) -> str:
        """Content of a text file in the config folder. A missing file is an error: it could hold rules."""
        name = self.str(key)
        if not name:
            return ""
        try:
            return (self.config / name).read_text(encoding="utf-8").strip()
        except OSError as e:
            raise ValueError(f"{key} = {name!r}: {e}") from None

    def instead(self, values: Mapping[str, Any]) -> "Settings":
        """The same with other values for some keys, for a part that is used twice."""
        other = copy.copy(self)
        names = {"KISTE_" + k.upper().replace(".", "_") for k in values} | {OLD_NAMES.get(k) for k in values}
        other.env = {k: v for k, v in self.env.items() if k not in names}
        other._toml = {**self._toml, **values}
        return other

    def unknown(self) -> list[str]:
        """Settings in kiste.toml that nobody asked for: typing mistakes. Tables of parts not in use do not count."""
        asked = self._asked | {"place"}   # only `kiste setup` and `kiste box` read it
        tables = {k.rpartition(".")[0] for k in asked}
        return sorted(k for k in self._toml if k not in asked and k.rpartition(".")[0] in tables)


def _zones() -> tuple[Path, str]:
    """Where the time zones are, and the name of the local one."""
    if WINDOWS:   # it has names of its own
        import tzdata
        import tzlocal
        return Path(tzdata.__file__).parent / "zoneinfo", os.environ.get("TZ") or tzlocal.get_localzone_name() or ""
    return Path("/usr/share/zoneinfo"), os.environ.get("TZ", "")


def timezone_rule() -> str:
    """The local time zone as a rule for the box, such as CET-1CEST,M3.5.0,M10.5.0/3. "" if unknown."""
    try:   # time zone files end with it in a line of its own
        folder, name = _zones()
        data = (folder / name if name else Path("/etc/localtime")).read_bytes()
        rule = data.rsplit(b"\n", 2)[-2].decode("ascii") if data.startswith(b"TZif") else ""
    except (OSError, IndexError, UnicodeDecodeError):
        return ""
    return rule if re.fullmatch(r"[\w<>+,./:-]{4,47}", rule) else ""


def timezone() -> str:
    """Name of the local time zone, for programs in containers."""
    if WINDOWS:
        return _zones()[1] or "UTC"
    link = os.path.realpath("/etc/localtime")
    return os.environ.get("TZ") or (link.partition("zoneinfo/")[2] or "UTC")
