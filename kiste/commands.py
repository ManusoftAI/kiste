"""The few things the server does by itself when they are said. The language says which words count (COMMANDS), whatever is
around them: "Kiste, learn my voice again please". Questions about them and longer messages go to the brain."""
from __future__ import annotations

import json
import re
from typing import Optional

MAX_WORDS = 9

# What the box is to do once the answer has been read out. It says with `can` how much of this it knows: 1 = all of these,
# 2 = also several, with a space between them, 3 = also server.<id>, one of those it sends as `servers`
BOX = {"do_meeting": "meeting.start", "do_meetings": "open.meetings", "do_dictations": "open.dictations", "do_settings": "open.settings", "do_setup": "open.setup",
       "do_home": "open.home", "do_louder": "volume.up", "do_quieter": "volume.down", "do_brighter": "brightness.up",
       "do_darker": "brightness.down"}
CAN_DO, CAN_DO_MORE, CAN_SWITCH, CAN_DICTATE = 1, 2, 3, 4
MOST = 5   # at once
DO_FRESH_S = 60   # an answer that is fetched later than this does nothing any more


def short(text: str, most: int = MAX_WORDS) -> bool:
    return len(re.findall(r"\w+", text)) <= most


def command(text: str, lang) -> Optional[str]:
    """learn, new, kids_on, kids_off, kids_state, one of BOX, or None. If two fit ("on or off"), it is none."""
    if not short(text):
        return None
    fits = [name for name, (needed, blocked) in lang.COMMANDS.items()
            if all(re.search(p, text, re.I) for p in needed) and not re.search(blocked, text, re.I)]
    return fits[0] if len(fits) == 1 else None


# ------------------------------------------------------------------ "connect me to the Mac"

def able(job: dict, what: str) -> Optional[bool]:
    """May the device be told to do this? None: it is none that does anything. The box says how far it has come, others name what they do."""
    if job.get("source") == "box":
        return job.get("can", 0) >= (CAN_DICTATE if what == "open.dictations" else CAN_DO)
    return what in job["does"] if job.get("does") else None


def servers(text: str) -> list[dict]:
    """The servers a box can choose from, as it sends them: [{"id": 1, "name": "Home", "place": "home", "on": true}]"""
    try:
        return [{"id": int(s["id"]), "name": " ".join(str(s["name"]).split())[:40], "place": str(s.get("place") or ""), "on": s.get("on") is True}
                for s in json.loads(text)[:8] if 0 < int(s["id"]) < 256 and str(s["name"]).strip()]
    except (ValueError, TypeError, KeyError, AttributeError):
        return []


def find_server(said: str, there: list[dict], lang=None) -> Optional[dict]:
    """The only one that fits what somebody calls it: its name, the beginning of it ("Mac" for "MacBook"), or where it is."""
    def plain(name: str) -> list[str]:
        words = re.findall(r"\w+", name.casefold())
        return [w for w in (re.sub(lang.SERVER_WORD, "", w) for w in words) if w] if lang else words
    words = plain(said)
    if not words:
        return None
    kind = next((k for k, p in lang.SERVER_PLACES.items() if re.fullmatch(p, " ".join(words))), None) if lang else None
    for fits in (lambda s: "".join(plain(s["name"])) == "".join(words),
                 lambda s: all(any(t == w or len(w) > 2 and t.startswith(w) for t in plain(s["name"])) for w in words),
                 lambda s: kind and re.fullmatch(lang.SERVER_PLACES[kind], " ".join(plain(s["name"]))),
                 lambda s: kind and s["place"] == kind):
        if hits := [s for s in there if fits(s)]:
            return hits[0] if len(hits) == 1 else None
    return None


def other_server(text: str, there: list[dict], lang) -> Optional[dict]:
    """Which server somebody wants to change to. None if it is about something else, or not clear: then the brain answers."""
    needed, blocked = getattr(lang, "SERVER", ((), ""))
    if not there or not needed or not short(text) or re.search(blocked, text, re.I):
        return None
    found = [re.search(p, text, re.I) for p in needed]
    return find_server(found[-1]["to"], there, lang) if all(found) else None
