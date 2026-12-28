"""Finds adapters by name.

"my-agent" as brain means, in this order:
    1. <extensions>/my-agent/adapter.py      your own (KISTE_EXTENSIONS, default: extensions/ next to app.py)
    2. kiste/adapters/brain/my_agent.py      built-in
Either file has a function `create(settings)`. Adapters run with all rights of the server: only use code you trust.
"""
from __future__ import annotations

import importlib
import importlib.util
import re
import sys
from pathlib import Path
from typing import Optional

from .contracts import Adapter, Brain, BrainSetup, SpeechToText, TextToSpeech, missing_in_language
from .settings import Settings

KINDS = {"brain": Brain, "stt": SpeechToText, "tts": TextToSpeech}
BUILTIN = Path(__file__).parent / "adapters"


def builtin(kind: str) -> list[str]:
    return sorted(p.stem.replace("_", "-") for p in (BUILTIN / kind).glob("[a-z]*.py"))


def available(kind: str, settings: Settings) -> list[str]:
    return sorted({*builtin(kind), *(p.parent.name for p in settings.extensions.glob("*/adapter.py"))})


def _own_module(name: str, path: Path):
    qualified = f"kiste_extension_{name.replace('-', '_')}_{path.stem}"
    spec = importlib.util.spec_from_file_location(qualified, path, submodule_search_locations=[str(path.parent)])
    module = importlib.util.module_from_spec(spec)
    sys.modules[qualified] = module   # so that the extension can import its own files: from . import helper
    spec.loader.exec_module(module)
    return module


def _find(kind: str, name: str, settings: Settings):
    if not re.fullmatch(r"[a-z0-9][a-z0-9_-]*", name):
        raise ValueError(f"bad adapter name {name!r}")
    path = settings.extensions / name / "adapter.py"
    if path.is_file():
        module = _own_module(name, path)
    else:
        module_name = name.replace("-", "_")
        path = BUILTIN / kind / f"{module_name}.py"
        if not path.is_file():
            raise ValueError(f"no {kind} adapter {name!r}, there are: {', '.join(available(kind, settings))}")
        module = importlib.import_module(f"kiste.adapters.{kind}.{module_name}")
    return module, path


def setup_of(name: str, settings: Settings) -> Optional[BrainSetup]:
    """What this brain says about installing and checking it. None = nothing."""
    module, path = _find("brain", name, settings)
    setup = getattr(module, "SETUP", None)
    if setup is not None and not isinstance(setup, BrainSetup):
        raise TypeError(f"{path}: SETUP is not a BrainSetup, see contracts.py")
    return setup


def setups(settings: Settings) -> dict[str, BrainSetup]:
    """Of all brains there are, by name. A broken extension must not be in the way of choosing another one."""
    out = {}
    for name in available("brain", settings):
        try:
            if setup := setup_of(name, settings):
                out[name] = setup
        except Exception as e:
            print(f"extensions/{name} does not work: {type(e).__name__}: {e}", file=sys.stderr)
    return out


def load(kind: str, name: str, settings: Settings) -> Adapter:
    module, path = _find(kind, name, settings)
    instance = module.create(settings)
    if not isinstance(instance, KINDS[kind]):
        raise TypeError(f"{path}: create() returned something that is not a {KINDS[kind].__name__}, see contracts.py")
    return Adapter(kind, name, path, instance)


def language(settings: Settings):
    """The language pack: your own <extensions>/<code>/language.py or kiste/lang/<code>/."""
    code = settings.str("language", "en")
    if not re.fullmatch(r"[a-z]{2,3}(-[a-z0-9]+)*", code):
        raise ValueError(f"bad language {code!r}, expected a code like \"de\"")
    path = settings.extensions / code / "language.py"
    if path.is_file():
        module = _own_module(code, path)
    else:
        folder = Path(__file__).parent / "lang"
        if not (folder / code).is_dir():
            raise ValueError(f"no language {code!r}, there are: {', '.join(sorted(p.parent.name for p in folder.glob('*/__init__.py')))}")
        module = importlib.import_module(f"kiste.lang.{code}")
    if missing := missing_in_language(module):
        raise TypeError(f"language {code!r} lacks {', '.join(missing)}, see contracts.py")
    return module
