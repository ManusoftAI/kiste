"""Numbers and pronunciation: what the voice gets to read."""
import re
from pathlib import Path

import pytest

from kiste.lang import de, en
from kiste.lang.de.numbers import numbers_to_words
from kiste.lexicon import Lexicon


@pytest.mark.parametrize("text,want", [
    ("um 15:41 Uhr", "um fünfzehn Uhr einundvierzig"), ("um 15:00", "um fünfzehn Uhr"),
    ("Am 9. Januar um acht", "Am neunten Januar um acht"), ("der 9. Januar", "der neunte Januar"),
    ("vom 9. bis 11. März", "vom neunten bis elften März"), ("am 3. und 4. Oktober", "am dritten und vierten Oktober"),
    ("am 19.12.", "am neunzehnten Dezember"), ("der 22.12.", "der zweiundzwanzigste Dezember"),
    ("192.168.1.55", "hundertzweiundneunzig Punkt hundertachtundsechzig Punkt eins Punkt fünfundfünfzig"),
    ("3,5 kWh", "drei Komma fünf Kilowattstunden"), ("3,05", "drei Komma null fünf"),
    ("14-16 Uhr", "vierzehn bis sechzehn Uhr"), ("642,96 €", "sechshundertzweiundvierzig Euro sechsundneunzig"),
    ("1.234 W", "tausendzweihundertvierunddreißig Watt"), ("-5 °C", "minus fünf Grad"), ("80%", "achtzig Prozent"),
    ("1 €", "ein Euro"), ("1,50 €", "ein Euro fünfzig"), ("1 h", "eine Stunde"), ("-1 °C", "minus ein Grad"),
    ("1 kWh", "eine Kilowattstunde"), ("1 kg", "ein Kilo"), ("21 h", "einundzwanzig Stunden"),
    ("um 1:30 Uhr", "um ein Uhr dreißig"), ("nur 1", "nur eins"), ("2026-12-22", "zweiundzwanzigster Dezember zweitausendsechsundzwanzig"),
    ("keine Zahl", "keine Zahl"),
])
def test_numbers(text, want):
    assert numbers_to_words(text) == want


@pytest.mark.parametrize("text", ["Version 20261221-235048", "am 31.12.2026 um 23:59", "1.234.567,89 €", "0800 1234567",
                                  "2026-12-22", "3/4", "99.99.9999", "7x8", "", "1..2", "12:99"])
def test_numbers_never_crash(text):
    numbers_to_words(text)


def test_pronunciation(tmp_path):
    own = tmp_path / "pronunciation.txt"
    lexicon = Lexicon(de.PRONUNCIATION, own)
    assert lexicon.apply("Die PV-Anlage") == "Die Pe Vau-Anlage"
    assert lexicon.apply("ha, sehr lustig") == "ha, sehr lustig", "abbreviations only in capital letters"
    assert lexicon.apply("mein SERVER und der Server") == "mein Sörwer und der Sörwer"
    own.write_text("# eigene Wörter\nserver = Server\nPV = Photovoltaik\nHome = Hohm\n")
    assert lexicon.apply("Server, PV, Home Assistant") == "Server, Photovoltaik, Hohm Ässistent", "your own entries win"
    own.unlink()
    assert lexicon.apply("Server") == "Sörwer"


@pytest.mark.parametrize("file", sorted((Path(de.__file__).parents[1]).glob("*/pronunciation.txt")), ids=lambda f: f.parent.name)
def test_lexicon_file(file):
    seen = set()
    for n, raw in enumerate(file.read_text().splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        assert re.fullmatch(r"[^=]+=[^=]+", line), f"Zeile {n}: {line}"
        word = line.split("=")[0].strip()
        assert word not in seen, f"Zeile {n}: {word} doppelt"
        seen.add(word)


@pytest.mark.parametrize("text,want", [
    ("At 14:30 on January 9, 2026.", "At two thirty P M on January ninth, twenty twenty-six."),
    ("9:05, 9:00, 7 pm, 9:30 am. Go", "nine oh five, nine o'clock, seven P M, nine thirty A M. Go"),
    ("$1,234.50, 5 €, £0.99", "one thousand two hundred and thirty-four dollars and fifty cents, five euros, ninety-nine pence"),
    ("the 3rd of May, 21.5 °C, 1 kWh, 12%", "the third of May, twenty-one point five degrees Celsius, one kilowatt hour, twelve percent"),
    ("version 1.2.3, call 555-1234", "version one dot two dot three, call five five five, one two three four"),
    ("2026-12-22: 3–5 days, -3 degrees", "December twenty-second, twenty twenty-six: three to five days, minus three degrees"),
])
def test_english_numbers(text, want):
    assert en.numbers_to_words(text) == want


@pytest.mark.parametrize("text", ["am 31.12.2026 um 23:59", "1,234,567.89 €", "0800 1234567", "3/4", "99-99-9999", "", "1..2",
                                  "12:99", "January 45", "$", "1,23,4", "0:00"])
def test_english_numbers_never_crash(text):
    en.numbers_to_words(text)
