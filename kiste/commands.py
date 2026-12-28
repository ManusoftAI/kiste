"""The few things the server does by itself when they are said. The language says which words count (COMMANDS), whatever is
around them: "Kiste, learn my voice again please". Questions about them and longer messages go to the brain."""
from __future__ import annotations

import re
from typing import Optional

MAX_WORDS = 9

# What the box is to do once the answer has been read out. It says with `can` how much of this it knows: 1 = all of these,
# 2 = also several, with a space between them
BOX = {"do_meeting": "meeting.start", "do_meetings": "open.meetings", "do_settings": "open.settings", "do_setup": "open.setup",
       "do_home": "open.home", "do_louder": "volume.up", "do_quieter": "volume.down", "do_brighter": "brightness.up",
       "do_darker": "brightness.down"}
CAN_DO, CAN_DO_MORE = 1, 2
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
