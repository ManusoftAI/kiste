"""Numbers as English words for the voice. Small voices often stumble over digits, times, money and units."""
from __future__ import annotations

import re

from num2words import num2words

MONTHS = ["January", "February", "March", "April", "May", "June", "July", "August", "September", "October",
          "November", "December"]
UNITS = {   # one, several
    "kWh": ("kilowatt hour", "kilowatt hours"), "Wh": ("watt hour", "watt hours"), "kW": ("kilowatt", "kilowatts"),
    "km/h": ("kilometer per hour", "kilometers per hour"), "mph": ("mile per hour", "miles per hour"),
    "km": ("kilometer", "kilometers"), "cm": ("centimeter", "centimeters"), "mm": ("millimeter", "millimeters"),
    "GB": ("gigabyte", "gigabytes"), "MB": ("megabyte", "megabytes"), "ms": ("millisecond", "milliseconds"),
    "min": ("minute", "minutes"), "kg": ("kilo", "kilos"), "lbs": ("pound", "pounds"), "ft": ("foot", "feet"),
    "°C": ("degree Celsius", "degrees Celsius"), "°F": ("degree Fahrenheit", "degrees Fahrenheit"),
    "°": ("degree", "degrees"), "%": ("percent", "percent"), "W": ("watt", "watts"), "V": ("volt", "volts"),
    "h": ("hour", "hours"),
}
MONEY = {"$": ("dollar", "dollars", "cent", "cents"), "€": ("euro", "euros", "cent", "cents"),
         "£": ("pound", "pounds", "penny", "pence")}

_MONTH = "|".join(MONTHS)
_AMOUNT = r"(\d{1,3}(?:,\d{3})+|\d+)(?:\.(\d{1,2}))?(?![\d])"
_RX_ISO = re.compile(r"\b(\d{4})-(\d\d)-(\d\d)\b")
_RX_DOTTED = re.compile(r"(?<![\w.])\d+(?:\.\d+){2,}(?![\w])")   # versions, IP addresses
_RX_ID = re.compile(r"(?<![\w.,-])\d+(?:-\d+)+(?![\w-])")
_RX_MONTH_DAY = re.compile(rf"\b({_MONTH}) (\d{{1,2}})(?:st|nd|rd|th)?\b(?![:.]\d)")
_RX_DAY_MONTH = re.compile(rf"\b(\d{{1,2}})(?:st|nd|rd|th)?(?= (?:of )?(?:{_MONTH})\b)")
_RX_ORDINAL = re.compile(r"\b(\d+)(?:st|nd|rd|th)\b")
_RX_TIME = re.compile(r"\b([01]?\d|2[0-3]):([0-5]\d)(?::[0-5]\d)?\b(?:\s*([ap])(?:\.\s?m\.|m\b))?", re.I)
_RX_HOUR = re.compile(r"\b(1[0-2]|[1-9])\s?([ap])(?:\.\s?m\.|m\b)", re.I)
_RX_MONEY = re.compile(rf"([$€£])\s?{_AMOUNT}")
_RX_MONEY_AFTER = re.compile(rf"(?<![\w.,]){_AMOUNT}\s?([$€£])")
_RX_RANGE = re.compile(r"(?<![\d.,-])(\d{1,4})\s*[–-]\s*(\d{1,4})(?![\d.,-]*\d)")
_RX_NUMBER = re.compile(
    r"(?<![\w.,])([-−])?(\d{1,3}(?:,\d{3})+|\d+)(?:\.(\d+))?(?:\s?(%s)(?![\w/]))?"
    % "|".join(sorted(map(re.escape, UNITS), key=len, reverse=True)))


def _int(digits: str) -> str:
    digits = digits.replace(",", "")
    if len(digits) > 7:   # order numbers, IDs
        return " ".join(num2words(int(c)) for c in digits)
    return num2words(int(digits)).replace(",", "")


def _year_or_int(digits: str) -> str:
    if len(digits) == 4 and 1100 <= int(digits) <= 2099:
        return num2words(int(digits), to="year")
    return _int(digits)


def _ordinal(day: str) -> str:
    return num2words(int(day), to="ordinal")


def _iso(m: re.Match) -> str:
    y, mo, d = m.groups()
    if not (1 <= int(mo) <= 12 and 1 <= int(d) <= 31):
        return m[0]
    return f"{MONTHS[int(mo) - 1]} {_ordinal(d)}, {_year_or_int(y)}"


def _id(m: re.Match) -> str:
    """Phone and order numbers digit by digit; short ones like "14-16" are ranges."""
    groups = m[0].split("-")
    if sum(map(len, groups)) <= 6:
        return m[0]
    return ", ".join(" ".join(num2words(int(c)) for c in g) for g in groups)


def _time(m: re.Match) -> str:
    hour, minute, half = int(m[1]), int(m[2]), (m[3] or "").lower()
    if not half and (hour > 12 or hour == 0):
        half = "p" if hour > 12 else "a"
    hour = hour % 12 or 12
    words = num2words(hour)
    if minute:
        words += (" oh " if minute < 10 else " ") + num2words(minute)
    elif not half:
        words += " o'clock"
    return words + (f" {half.upper()} M" if half else "")


def _money(whole: str, cents: str | None, sign: str) -> str:
    one, many, cent, cents_ = MONEY[sign]
    n, c = int(whole.replace(",", "")), int((cents or "0").ljust(2, "0"))
    small = f"{_int(str(c))} {cent if c == 1 else cents_}"
    if n == 0 and c:
        return small
    big = f"{_int(whole)} {one if n == 1 else many}"
    return f"{big} and {small}" if c else big


def _number(m: re.Match) -> str:
    sign, whole, fraction, unit = m.groups()
    words = _int(whole) if unit or fraction or "," in whole else _year_or_int(whole)
    if fraction:
        words += " point " + " ".join(num2words(int(c)) for c in fraction)
    if unit:
        words += " " + UNITS[unit][0 if whole == "1" and not fraction else 1]
    return ("minus " if sign else "") + words


def numbers_to_words(text: str) -> str:
    text = _RX_ISO.sub(_iso, text)
    text = _RX_DOTTED.sub(lambda m: " dot ".join(_int(g) for g in m[0].split(".")), text)
    text = _RX_ID.sub(_id, text)
    text = _RX_TIME.sub(_time, text)
    text = _RX_HOUR.sub(lambda m: f"{_int(m[1])} {m[2].upper()} M", text)
    text = _RX_MONTH_DAY.sub(lambda m: f"{m[1]} {_ordinal(m[2])}" if 1 <= int(m[2]) <= 31 else m[0], text)
    text = _RX_DAY_MONTH.sub(lambda m: _ordinal(m[1]) if 1 <= int(m[1]) <= 31 else m[0], text)
    text = _RX_ORDINAL.sub(lambda m: _ordinal(m[1]), text)
    text = _RX_MONEY.sub(lambda m: _money(m[2], m[3], m[1]), text)
    text = _RX_MONEY_AFTER.sub(lambda m: _money(m[1], m[2], m[3]), text)
    text = _RX_RANGE.sub(r"\1 to \2", text)
    text = _RX_NUMBER.sub(_number, text)
    return re.sub(r"\s{2,}", " ", text)
