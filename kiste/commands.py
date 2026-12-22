"""The few things the server does by itself when they are said. The language says which words count (COMMANDS), whatever is
around them: "Kiste, learn my voice again please". Questions about them and longer messages go to the brain."""
from __future__ import annotations

import re
from typing import Optional

MAX_WORDS = 9


def short(text: str, most: int = MAX_WORDS) -> bool:
    return len(re.findall(r"\w+", text)) <= most


def command(text: str, lang) -> Optional[str]:
    """learn, new, kids_on, kids_off, kids_state, or None. If two fit ("on or off"), it is none."""
    if not short(text):
        return None
    fits = [name for name, (needed, blocked) in lang.COMMANDS.items()
            if all(re.search(p, text, re.I) for p in needed) and not re.search(blocked, text, re.I)]
    return fits[0] if len(fits) == 1 else None
