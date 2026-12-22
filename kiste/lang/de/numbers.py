"""Turns numbers into German words for the voice.

Pocket TTS (german_24l) reads digits as gibberish ("15 Uhr 41" -> "Wix Uhr"). So every text is rewritten here before it
is spoken: times, dates, IP addresses, decimals, percent, euros, degrees, units, years, ranges. Whatever is not
recognised is read as a normal number.
"""
from __future__ import annotations

import re

from num2words import num2words

MONTHS = ["Januar", "Februar", "März", "April", "Mai", "Juni", "Juli", "August", "September", "Oktober",
          "November", "Dezember"]

# After "der" (nominative with article): "der zweiundzwanzigste"
_NOMINATIVE = re.compile(r"\b(?:der|Der)\s*$")
# After these words a date is in the dative/accusative: "am neunzehnten", otherwise "der neunzehnte"
_DATIVE = re.compile(r"\b(?:am|vom|zum|bis|ab|seit|den|dem|Am|Vom|Zum|Bis|Ab|Seit|Den|Dem|bis zum|ab dem)\s*$")

UNITS = {
    "kWh": "Kilowattstunden", "Wh": "Wattstunden", "kW": "Kilowatt", "mAh": "Milliamperestunden",
    "mV": "Millivolt", "km/h": "Kilometer pro Stunde", "km": "Kilometer", "GB": "Gigabyte", "MB": "Megabyte",
    "KB": "Kilobyte", "ms": "Millisekunden", "dBm": "dBm", "m³": "Kubikmeter", "m²": "Quadratmeter",
    "ct": "Cent", "kg": "Kilo", "W": "Watt", "V": "Volt", "s": "Sekunden", "min": "Minuten", "°C": "Grad", "°": "Grad", "%": "Prozent", "€": "Euro", "h": "Stunden",
}


# "1 €" is "ein Euro", not "eins Euro"; units in the singular
ONE = {
    "kWh": "eine Kilowattstunde", "Wh": "eine Wattstunde", "mAh": "eine Milliamperestunde", "ms": "eine Millisekunde",
    "s": "eine Sekunde", "min": "eine Minute", "h": "eine Stunde",
}


def _n(value: int | float) -> str:
    # spoken "hundertzwei", "tausendvierzig" instead of "einhundertzwei", "eintausendvierzig"
    return re.sub(r"\bein(hundert|tausend)", r"\1", num2words(value, lang="de"))


def _int(s: str) -> str:
    """Whole number; very long ones (versions, IDs) digit by digit."""
    if len(s) > 7:
        return _digits(s)
    return _n(int(s))


def _year_or_int(s: str) -> str:
    v = int(s)
    if len(s) == 4 and 1100 <= v <= 2099:
        return num2words(v, lang="de", to="year")
    return _int(s)


def _ordinal(day: int, before: str) -> str:
    word = num2words(day, lang="de", to="ordinal")   # "neunzehnte"
    if _NOMINATIVE.search(before):
        return word
    return word + ("n" if _DATIVE.search(before) else "r")


def _time(m: re.Match) -> str:
    h, mi = int(m.group(1)), int(m.group(2))
    # swallows an "Uhr" that follows (group 3)
    hour = "ein" if h == 1 else _n(h)
    return f"{hour} Uhr" if mi == 0 else f"{hour} Uhr {_n(mi)}"


def _date(m: re.Match, text: str) -> str:
    d, mo, y = int(m.group(1)), int(m.group(2)), m.group(3)
    if not (1 <= d <= 31 and 1 <= mo <= 12):
        return m.group(0)
    out = f"{_ordinal(d, text[:m.start()])} {MONTHS[mo - 1]}"
    if y:
        if len(y) == 2:
            y = "20" + y
        out += " " + _year_or_int(y)
    return out


def _decimal(int_part: str, frac: str) -> str:
    # read decimals one by one ("3,05" -> "drei Komma null fünf"), short ones as a number ("3,5" -> "drei Komma fünf")
    head = _n(int(int_part.replace(".", "")))
    tail = _n(int(frac)) if len(frac) <= 2 and not frac.startswith("0") else " ".join(_n(int(c)) for c in frac)
    return f"{head} Komma {tail}"


_RX_IP = re.compile(r"\b(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})\b")
_RX_TIME = re.compile(r"\b([01]?\d|2[0-3]):([0-5]\d)(?::[0-5]\d)?(\s*Uhr\b)?")
_RX_DATE = re.compile(r"\b(\d{1,2})\.(\d{1,2})\.(\d{4}|\d{2}(?!\d))?")
_RX_RANGE = re.compile(r"(?<![\d.,])(\d{1,4})\s*[–-]\s*(\d{1,4})(?![\d.,])")
_RX_EURO = re.compile(r"(\d+(?:\.\d{3})*)(?:,(\d{1,2}))?\s*€")
_RX_NUMBER = re.compile(
    r"(?<![\w.,])(-|−)?(\d{1,3}(?:\.\d{3})+|\d+)(?:([,.])(\d+))?"
    r"(?:\s?(kWh|Wh|kW|mAh|mV|km/h|km|GB|MB|KB|ms|min|m³|m²|ct|kg|°C|°|%|h|W|V|s)(?![\w/]))?"
)


def _digits(s: str) -> str:
    return " ".join(_n(int(c)) for c in s)


# Numbers in groups with a hyphen (versions, order numbers): group by group, digit by digit
_RX_ID = re.compile(r"(?<![\w.,])\d+(?:-\d+)+(?![\w.,])")


def _id(m: re.Match) -> str:
    groups = m.group(0).split("-")
    if sum(len(g) for g in groups) <= 6:
        return m.group(0)   # short ranges like "14-16" are left to _RX_RANGE
    return ", ".join(_digits(g) for g in groups)


_RX_ISO = re.compile(r"\b(\d{4})-(\d{2})-(\d{2})\b")


def _iso(m: re.Match, text: str) -> str:
    y, mo, d = m.groups()
    if not (1 <= int(mo) <= 12 and 1 <= int(d) <= 31):
        return m.group(0)
    return f"{_ordinal(int(d), text[:m.start()])} {MONTHS[int(mo) - 1]} {_year_or_int(y)}"


# "9. Januar", "vom 9. bis 11. März", "9. und 10. Mai"
_RX_DAY = re.compile(r"(?<![\w.,])(\d{1,2})\.(?=\s+(?:(?:bis|und|oder)\s+(?:zum\s+)?\d{1,2}\.\s+)?(?:%s)\b)" % "|".join(MONTHS))


def _day(m: re.Match) -> str:
    day = int(m.group(1))
    if not 1 <= day <= 31:
        return m.group(0)
    before = re.sub(r"\d{1,2}\.\s+(?:bis|und|oder)\s+(?:zum\s+)?$", "", m.string[:m.start()])   # same case for both days
    return _ordinal(day, before)


def numbers_to_words(text: str) -> str:
    src = text
    text = _RX_ISO.sub(lambda m: _iso(m, src), text)
    text = _RX_ID.sub(_id, text)
    # IP-Adressen vor allem anderen ("10.0.0.55")
    text = _RX_IP.sub(lambda m: " Punkt ".join(_n(int(g)) for g in m.groups()), text)
    # Uhrzeiten "15:41", "15:41 Uhr", "15:00"
    text = _RX_TIME.sub(_time, text)
    # Datum "19.12.2026", "19.12.26", "19.12."
    text = _sub_dates(text)
    text = _RX_DAY.sub(_day, text)
    # Bereiche "14-16 Uhr", "3–5 Tage" -> "bis"
    text = _RX_RANGE.sub(r"\1 bis \2", text)
    # Euro "642,96 €" -> "sechshundertzweiundvierzig Euro sechsundneunzig"
    text = _RX_EURO.sub(_euro, text)
    # the remaining numbers with a unit
    text = _RX_NUMBER.sub(_number, text)
    return re.sub(r"\s{2,}", " ", text)


def _sub_dates(text: str) -> str:
    out, last = [], 0
    for m in _RX_DATE.finditer(text):
        out.append(text[last:m.start()])
        out.append(_date(m, text))
        last = m.end()
    out.append(text[last:])
    return "".join(out)


def _euro(m: re.Match) -> str:
    euros = _n(int(m.group(1).replace(".", "")))
    if euros == "eins":
        euros = "ein"
    cents = m.group(2)
    if cents and int(cents):
        return f"{euros} Euro {_n(int(cents.ljust(2, '0')))}"
    return f"{euros} Euro"


def _number(m: re.Match) -> str:
    sign, whole, sep, frac, unit = m.groups()
    if "." in whole:                                # Tausenderpunkte "1.234"
        words = _n(int(whole.replace(".", "")))
        if sep == "," and frac:
            words = _decimal(whole, frac)
    elif sep and frac:
        words = _decimal(whole, frac)               # "3,5" and English "3.5"
    else:
        words = _year_or_int(whole) if not unit else _int(whole)
    if unit and words == "eins":
        words = ONE.get(unit, "ein " + UNITS[unit])
    elif unit:
        words += " " + UNITS[unit]
    if sign:
        words = "minus " + words
    return words


if __name__ == "__main__":
    import sys
    print(numbers_to_words(" ".join(sys.argv[1:])))
