"""What the server does by itself when it is said. Free around the words that count, but no question about it is a command."""
import pytest

from kiste.commands import command
from kiste.lang import de, en

GERMAN = {
    "learn": ["Lerne meine Stimme.", "Kiste, lerne meine Stimme wieder.", "Gibst du leine mal meine Stimme wieder.", "Kannst du bitte meine Stimme lernen?",
              "Merk dir meine Stimme", "Stimme neu anlernen", "Kiste, meine Stimme lernen, du musst.", "Ich möchte, dass du nochmal meine Stimme lernst"],
    "new": ["Kiste, starte bitte ein neues Gespräch.", "Lass uns ein neues Thema anfangen", "Fang bitte von vorne an", "Ich möchte das Thema wechseln, neues Thema"],
    "kids_on": ["Kindermodus an!", "Kiste, mach mal bitte den Kindermodus an.", "Schalte den Kinder-Modus wieder ein", "Aktiviere den Kindermodus",
                "Kannst du den Kindermodus wieder anstellen?", "Geh in den Kindermodus", "Kindersicherung rein", "den Kindermodus einschalten du musst.", "Ich hätte gern den Modus für Kinder an"],
    "kids_off": ["Kindermodus aus.", "Mach den Kindermodus wieder aus", "Kannst du den Kindermodus ausschalten?", "Kindermodus beenden", "Kindermodus wieder abstellen", "Raus aus dem Kindermodus"],
    "kids_state": ["Ist der Kindermodus an?", "Läuft der Kindermodus gerade?", "Ist der Kindermodus noch aus?", "Bist du im Kindermodus?"],
    "do_meeting": ["Kiste, starte ein Meeting.", "Starte bitte das Meeting", "Nimm ein Meeting auf", "Kannst du ein Meeting aufnehmen?", "Fang mit dem Meeting an", "Kiste, fange an, ein Meeting aufzuzeichnen."],
    "do_meetings": ["Öffne die Meetings", "Zeig mir die Meetings", "Kiste, öffne die Meeting-App", "Starte die Meeting-App"],
    "do_settings": ["Öffne die Einstellungen", "Kiste, geh in die Einstellungen."],
    "do_setup": ["Zeig den QR-Code zum Einrichten", "Zeig mir den QR-Code", "Öffne die Einrichtung"],
    "do_home": ["Geh zum Startbildschirm", "Zurück zum Startbildschirm"],
    "do_louder": ["Lauter!", "Kiste, mach mal bitte lauter.", "Sprich etwas lauter", "Kannst du ein bisschen lauter sprechen?"],
    "do_quieter": ["Leiser", "Die Kiste machen wir ein bisschen leiser.", "Kiste, sei bitte leiser", "Mach dich leiser", "Stell den Ton leiser"],
    "do_brighter": ["Mach das Display heller", "Bildschirm heller"],
    "do_darker": ["Mach den Bildschirm bitte etwas dunkler"],
    None: ["Wann startet das Meeting?", "Starte das Meeting um acht Uhr", "Nimm das Meeting in den Kalender auf", "Starte ein Meeting mit Anna", "Welche Meetings habe ich heute?",
           "Zeig mir die Meetings von heute", "Hast du das Meeting aufgenommen?", "Mach die Musik lauter", "Da waren lauter Leute", "Mach die Heizung leiser", "Die Musik machen wir leiser", "Mach das Licht heller", "Heller", "Zeig den QR-Code vom Gäste-WLAN",
           "Zeig mir die Einstellungen der Heizung", "Starte nicht das Meeting", "Beende das Meeting", "Wie lerne ich, meine Stimme zu schonen?", "Hast du meine Stimme gelernt?", "Lerne meine Stimme ist ein schönes Lied", "Merk dir, meine Stimme ist heiser",
           "Lerne nicht meine Stimme", "Was ist der Kindermodus?", "Mach den Kindermodus nicht an", "Mach den Kindermodus um acht Uhr an", "Kindermodus an oder aus", "Mach den Kindermodus für eine Stunde an", "Stell die Heizung im Kinderzimmer aus",
           "Was macht der Kindermodus, wenn er an ist?", "Kinder mögen Licht, mach es an", "Mach das Licht an", "Mach bitte ein neues Gespräch mit Anna aus",
           "Schreib auf, dass ich morgen den Kindermodus an der Kiste einmal mit den Kindern an machen will", ""],
}
ENGLISH = {
    "learn": ["Learn my voice.", "Kiste, please learn my voice again", "Can you get to know my voice?", "Kiste, my voice you must learn", "Could you please learn my voice again?"],
    "new": ["Kiste, please start a new conversation", "Let's open a new chat", "Let's start a new conversation"],
    "kids_on": ["Kids mode on", "Turn the kids mode on please", "Enable kid's mode", "Turn on the kids mode", "Switch to children's mode"],
    "kids_off": ["Kids mode off", "Turn off the kids mode again", "Stop children's mode", "Leave child mode"],
    "kids_state": ["Is the kids mode on?"],
    "do_meeting": ["Kiste, start a meeting", "Please record the meeting", "Can you record a meeting?"],
    "do_meetings": ["Open the meetings", "Show me my meetings", "Open the meeting app"],
    "do_settings": ["Open the settings"],
    "do_setup": ["Show me the QR code", "Show the QR code for the setup"],
    "do_home": ["Go to the start screen", "Back to the home screen"],
    "do_louder": ["Louder", "Speak a bit louder please", "Turn the volume up"],
    "do_quieter": ["Quieter please", "Turn it down the volume"],
    "do_brighter": ["Make the display brighter"],
    "do_darker": ["Make the screen a bit darker"],
    None: ["When does the meeting start?", "Start the meeting at eight", "Start a meeting with Anna", "Make the music louder", "Make the lights brighter", "Show the meetings of today", "Did you learn my voice?", "How do I learn my voice part?", "What is the kids mode?", "Don't turn the kids mode on", "Turn the kids mode on at eight", "Turn on the light"],
}


@pytest.mark.parametrize("lang,all_of_them", [(de, GERMAN), (en, ENGLISH)], ids=["de", "en"])
def test_what_is_a_command(lang, all_of_them):
    wrong = [(t, got, want) for want, texts in all_of_them.items() for t in texts if (got := command(t, lang)) != want]
    assert not wrong
    assert command(lang.LEARN_VOICE_EXAMPLE, lang) == "learn"
    assert not [s for s in lang.LESSON_SENTENCES if command(s, lang)]


def say(w, text, **fields):
    w.heard = text
    return w.ask(**fields)


def test_kids_mode_by_voice(world):
    w = world(VOICE_KIDS="")
    assert w.ask((0.1, 3.0))["who"] == "reject"
    assert say(w, "Ist der Kindermodus an?", voice=(0.8, 3.0))["answer"] == de.KIDS_IS_OFF
    assert say(w, "Kiste, mach den Kindermodus an")["answer"] == de.KIDS_ON and not w.turns
    assert say(w, "Ist der Kindermodus an?")["answer"] == de.KIDS_IS_ON
    assert str(w.server.settings.data / "kids") in w.owner.instructions   # the brain knows where the questions are
    assert say(w, "Warum ist der Himmel blau?", voice=(0.1, 3.0))["who"] == "kids"
    j = say(w, "Mach den Kindermodus aus")   # a child
    assert j["who"] == "kids" and w.kids.enabled and w.calls[-1][0] == "kids"
    assert say(w, "Mach den Kindermodus aus", voice=(0.8, 3.0))["answer"] == de.KIDS_OFF
    assert say(w, "Warum ist der Himmel blau?", voice=(0.1, 3.0))["who"] == "reject"


def test_kids_mode_needs_the_voice_check(world):
    w = world(VOICE_KIDS="", VOICE_SPEAKER="off")
    assert say(w, "Kindermodus an")["answer"] == de.KIDS_NEEDS_VOICE and not w.kids.enabled

def test_kids_mode_needs_its_login(world):
    w = world(VOICE_KIDS="")
    w.kids.brain.is_ready = False
    assert say(w, "Kindermodus an")["answer"] == de.KIDS_NOT_READY and not w.kids.enabled


def test_an_unchecked_word_switches_nothing(w):
    w.ask((0.8, 3.0))
    j = say(w, "Kindermodus aus", voice=(0.3, 0.8))
    assert (j["who"], j["answer"]) == ("short", de.TOO_SHORT) and w.kids.enabled


def test_the_latest_decision_wins(tmp_path):
    from kiste.profiles import KidsSwitch
    f = tmp_path / "kids-mode.json"
    assert not KidsSwitch(f, False).on() and KidsSwitch(f, True).on()
    KidsSwitch(f, True).turn(False)
    assert not KidsSwitch(f, True).on()    # said later than set, also after a restart
    assert not KidsSwitch(f, False).on()
    KidsSwitch(f, False).turn(True)
    assert KidsSwitch(f, False).on() and KidsSwitch(f, True).on()
    f.write_text("[]")
    assert not KidsSwitch(f, False).on()


def test_new_conversation_in_other_words(w):
    j = say(w, "Kiste, starte bitte ein neues Gespräch.")
    assert j["answer"] == de.NEW_CONVERSATION and not w.turns
