"""Where dictated text goes: what is special about writing into one program. One text file each, <name>.toml, no code:

    1. <extensions>/targets/<name>.toml    your own, wins over a built-in one with the same name
    2. kiste/targets/<name>.toml           built-in

The guide with every key is docs/targets.md. The app on the computer fetches the list with every dictation (`for_app`) and finds out itself
which one it is, so the title of a window never leaves that computer; the server only hears the name. Its instructions go to the brain that
corrects the text. A file counts from the next dictation on, without a restart.
"""
from __future__ import annotations

import logging
import re
import tomllib
from dataclasses import dataclass, field
from pathlib import Path
from typing import Optional

log = logging.getLogger("kiste.targets")

BUILTIN = Path(__file__).parent
SYSTEMS = ("mac", "windows", "linux")
LAYERS = ("general", *SYSTEMS)   # files with these names count for every program, or for all on that system
NAME = re.compile(r"[a-z0-9][a-z0-9_-]{0,39}")
KEYS = re.compile(r"(?:(?:ctrl|shift|alt|cmd)\+)*(?:[a-z0-9]|enter|backspace|delete|insert|escape|tab|space|left|right|up|down|home|end)")
# What the app can do differently: the values that are allowed, the first one is what it does if nothing is set. See Behavior in client/core/src/target.rs
BEHAVIOR = {
    "insert": ("paste", "type"),
    "selection": ("auto", "accessibility", "copy", "none"),
    "replace": ("select", "backspace", "none"),
    "copies_line": (False, True),
    "one_line": (False, True),
    "space_after": (True, False),
    "paste": KEYS, "copy": KEYS, "enter": KEYS,
    "before": [KEYS], "after": [KEYS],
}
SHAPE = {"name": str, "based_on": str, "match": dict, "write": dict, "behavior": dict, "test": list}
MATCH = (*SYSTEMS, "title")
WRITE = {"instructions": str, "rewrite": bool}
TEST = {"say": str, "marked": str, "before": str, "expect": (str, list), "never": (str, list), "change": str}


class Wrong(ValueError):
    """The file does not keep to docs/targets.md."""


@dataclass(frozen=True)
class Target:
    id: str
    name: str
    path: Path
    based_on: str = ""
    programs: dict = field(default_factory=dict)   # {system: [names]}
    title: tuple = ()
    instructions: str = ""
    rewrite: bool = False
    behavior: dict = field(default_factory=dict)   # with a table for each system
    tests: tuple = ()


def _need(ok, message: str) -> None:
    if not ok:
        raise Wrong(message)


def _table(where: str, table: dict, known) -> dict:
    if unknown := sorted(set(table) - set(known)):
        raise Wrong(f"{where}: unknown {', '.join(unknown)}; there are {', '.join(known)}")
    return table


def _texts(where: str, value) -> tuple:
    value = [value] if isinstance(value, str) else value
    _need(isinstance(value, list) and all(isinstance(v, str) and v.strip() for v in value), f"{where}: has to be a text or a list of texts")
    return tuple(value)


def _behavior(where: str, table: dict, systems: bool = True) -> dict:
    out = {}
    for key, value in _table(where, table, (*BEHAVIOR, *(SYSTEMS if systems else ()))).items():
        at = f"{where}.{key}"
        if key in SYSTEMS:
            _need(isinstance(value, dict), f"{at}: has to be a table")
            out[key] = _behavior(at, value, False)
            continue
        allowed = BEHAVIOR[key]
        if isinstance(allowed, tuple):
            _need(any(value is a or (isinstance(a, str) and value == a) for a in allowed), f"{at}: has to be one of {', '.join(map(str, allowed)).lower()}")
        else:
            for keys in _texts(at, value) if isinstance(allowed, list) and value != [] else [] if isinstance(allowed, list) else [value]:
                _need(isinstance(keys, str) and KEYS.fullmatch(keys), f"{at}: {keys!r} are no keys, they are written like \"ctrl+shift+v\"")
            value = [value] if isinstance(allowed, list) and isinstance(value, str) else value
        out[key] = value
    return out


def read(path: Path) -> Target:
    """One file. Raises Wrong with a sentence that says what to change."""
    _need(NAME.fullmatch(path.stem), f"{path.name}: the name of the file may have a-z, 0-9, - and _")
    try:
        data = tomllib.loads(path.read_text(encoding="utf-8"))
    except (tomllib.TOMLDecodeError, UnicodeDecodeError) as e:
        raise Wrong(f"{path.name} is no TOML: {e}") from None
    _table(path.name, data, SHAPE)
    for key, kind in SHAPE.items():
        _need(isinstance(data.get(key, kind()), kind), f"{key}: has to be a {kind.__name__}")
    match, write = _table("match", data.get("match", {}), MATCH), _table("write", data.get("write", {}), WRITE)
    for key, kind in WRITE.items():
        _need(isinstance(write.get(key, kind()), kind), f"write.{key}: has to be a {kind.__name__}")
    tests = data.get("test", [])
    for n, test in enumerate(tests, 1):
        _need(isinstance(test, dict) and _table(f"test {n}", test, TEST) and test.get("say"), f"test {n}: `say` is missing")
        for key, kind in TEST.items():
            _need(isinstance(test.get(key, ""), kind) or not test.get(key), f"test {n}: {key} has the wrong shape")
        _need(not (test.get("marked") and test.get("before")), f"test {n}: either `marked` or `before`")
        _need(test.get("expect") or test.get("never") or "change" in test, f"test {n}: `expect`, `never` or `change` is missing")
    programs = {s: _texts(f"match.{s}", match[s]) for s in SYSTEMS if s in match}
    title, based_on = _texts("match.title", match["title"]) if "title" in match else (), data.get("based_on", "")
    if path.stem in LAYERS:
        _need(not (match or based_on), f"{path.name} counts for every program, so it has neither `match` nor `based_on`")
    else:
        _need(programs or title, "match: say how to recognise the program, with mac, windows, linux or title")
    return Target(path.stem, data.get("name") or path.stem, path, based_on, programs, title, write.get("instructions", "").strip(),
                  write.get("rewrite", False), _behavior("behavior", data.get("behavior", {})), tuple(tests))


class Targets:
    def __init__(self, own: Path):
        self.folders = (own, BUILTIN)   # the first one wins
        self._told: set = set()

    def files(self) -> dict[str, Path]:
        out = {}
        for folder in self.folders:
            for path in sorted(folder.glob("*.toml")):
                out.setdefault(path.stem, path)
        return out

    def all(self) -> dict[str, Target]:
        """A broken file is left out and named in the log, the others work."""
        out = {}
        for name, path in self.files().items():
            try:
                out[name] = read(path)
            except (Wrong, OSError) as e:
                if (said := f"{path}: {e}") not in self._told:
                    self._told.add(said)
                    log.warning("this target is left out: %s", said)
        return out

    @staticmethod
    def line(name: str, there: dict[str, Target], system: str = "") -> list[Target]:
        """The files that count for it, the most general one first."""
        own, at = [], there.get(name)
        while at and at not in own:
            own.append(at)
            _need(not at.based_on or at.based_on in there, f"{at.id}: based_on: there is no target {at.based_on!r}")
            at = there.get(at.based_on)
        _need(at is None, f"{name}: based_on goes round in a circle")
        return [there[n] for n in ("general", system) if n in there] + own[::-1]

    def resolve(self, name: str, system: str, there: Optional[dict] = None) -> dict:
        """Everything about it in one: what is said later counts, instructions add up."""
        line = self.line(name, self.all() if there is None else there, system)
        behavior, programs, title = {}, (), ()
        for t in line:
            behavior |= {k: v for k, v in t.behavior.items() if k not in SYSTEMS} | t.behavior.get(system, {})
            programs, title = t.programs.get(system, () if t.programs else programs), t.title or title
        return {"id": name, "name": line[-1].name if line and line[-1].id == name else "", "programs": list(programs), "title": list(title), "behavior": behavior,
                "instructions": "\n".join(t.instructions for t in line if t.instructions), "rewrite": any(t.rewrite for t in line)}

    def for_app(self, system: str) -> list[dict]:
        """In the order in which the app tries them: those that look at the title first. The last one is for every other program."""
        out, there = [], self.all()
        for name in there:
            if name in LAYERS:
                continue
            try:
                one = self.resolve(name, system, there)
            except Wrong as e:
                log.warning("this target is left out: %s", e)
                continue
            if one["programs"] or (one["title"] and not any(t.programs for t in self.line(name, there))):   # there is such a program on this system
                out.append(one)
        out.sort(key=lambda t: (not t["title"], not t["programs"], there[t["id"]].path.parent != self.folders[0], t["id"]))
        out.append(self.resolve("", system, there) | {"id": ""})
        return [{k: t[k] for k in ("id", "programs", "title", "behavior")} for t in out]

    def writing(self, name: str, system: str) -> tuple[str, bool]:
        """The instructions for the brain, and whether it may use other words than those that were said."""
        try:
            one = self.resolve(name if NAME.fullmatch(name) else "", system if system in SYSTEMS else "")
        except Wrong as e:
            log.warning("target %s: %s", name, e)
            return "", False
        if not one["instructions"]:
            return "", one["rewrite"]
        into = f"The text goes into {one['name']}. " if one["name"] else ""
        return f"{into}What counts there:\n{one['instructions']}", one["rewrite"]
