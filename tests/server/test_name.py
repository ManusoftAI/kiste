"""The recognition seldom knows the word "Kiste". What it makes of it is put right, but no real sentence is bent."""
import pytest

from kiste.lang import de, en


def heard(lang, text):
    return lang.MISHEARD_NAME.sub(r"\g<1>Kiste", text, count=1)


@pytest.mark.parametrize("text,right", [
    ("Kifte, regnet es heute Abend?", "Kiste, regnet es heute Abend?"), ("Hey Kirste, wie geht's?", "Hey Kiste, wie geht's?"),
    ("Kisst ihr, was geht?", "Kiste, was geht?"), ("Christe, bist du wieder da?", "Kiste, bist du wieder da?"),
    ("Dieste, merkt ihr das?", "Kiste, merkt ihr das?"), ("So, piste, du bist jetzt da.", "So, Kiste, du bist jetzt da."),
    ("Baukiste, was ist da?", "Kiste, was ist da?"), ("Hallo Piste!", "Hallo Kiste!"),
    ("Gehst du, auf welchem Server läufst du?", "Kiste, auf welchem Server läufst du?")])
def test_german(text, right):
    assert heard(de, text) == right


@pytest.mark.parametrize("text", [
    "Piste und Lift sind offen, oder?", "Küste oder Berge, was ist schöner?", "Wie lang ist die Piste?", "Die Kiste steht im Keller.",
    "Kisten brauche ich noch.", "Kistenweise Wasser bitte.", "Christen feiern Weihnachten.", "Küsst ihr euch?", "Gibst du mir einen Tipp?", "Kiste, wie spät ist es?"])
def test_german_stays(text):
    assert heard(de, text) == text


@pytest.mark.parametrize("text,right", [
    ("Kissed, what's the weather like?", "Kiste, what's the weather like?"), ("Hey Kister, are you there?", "Hey Kiste, are you there?"),
    ("Hello Kissed her.", "Hello Kiste."), ("Kisto, what's up?", "Kiste, what's up?"),
    ("Kissed her yesterday.", "Kissed her yesterday."), ("The gist, please.", "The gist, please."), ("Keystone species are what?",) * 2])
def test_english(text, right):
    assert heard(en, text) == right


def test_in_the_pipeline(w):
    w.heard = "Christe, neues Gespräch. Wie spät ist es?"
    j = w.ask()
    assert j["transcript"].startswith("Kiste, ") and w.turns[-1].text == "Wie spät ist es?" and w.turns[-1].session is None
