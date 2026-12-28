"""kiste.toml, environment, old names, language packs, and that nothing personal is left in the code."""
import re
import subprocess
import tomllib

import pytest

from kiste import registry, settings as settings_module
from kiste.box import SETTINGS, settings_for_box
from kiste.lang import de, en
from kiste.settings import OLD_NAMES, ROOT, Settings


@pytest.fixture
def make(tmp_path):
    def build(toml="", **env):
        (tmp_path / "config").mkdir(exist_ok=True)
        (tmp_path / "config/kiste.toml").write_text(toml)
        return Settings(env, root=tmp_path)
    return build


def test_environment_wins_over_file_over_default(make):
    toml = 'stt = "whisper"\n[piper]\nvoice = "file"\n[owner]\nsession_idle_min = 5\n'
    assert make().str("piper.voice", "default") == "default"
    assert make(toml).str("piper.voice") == "file" and make(toml).int("owner.session_idle_min", 30) == 5
    assert make(toml, VOICE_PIPER_VOICE="old").str("piper.voice") == "old"
    assert make(toml, VOICE_PIPER_VOICE="old", KISTE_PIPER_VOICE="new").str("piper.voice") == "new"
    assert make(toml).str("stt") == "whisper"


@pytest.mark.parametrize("value,want", [("true", True), ("false", False), ('"off"', False), ('"on"', True), ("0", False)])
def test_switches(make, value, want):
    assert make(f"[kids]\nenabled = {value}\n").on("kids.enabled", not want) is want


def test_typing_mistakes_are_noticed(make):
    s = make('place = "home"\n[piper]\nvoise = "x"\n[my-own]\nword = "y"\n')   # place: only read by `kiste box`
    s.str("piper.voice"), s.str("port")
    assert s.unknown() == ["piper.voise"], "tables nobody uses right now are fine"
    assert s.str("my_own.word") == "y"
    with pytest.raises(ValueError, match="kiste.toml"):
        make("[piper\n")


def test_missing_rules_are_an_error(make, tmp_path):
    s = make('[kids]\ninstructions = "family.md"\n')
    with pytest.raises(ValueError, match="family.md"):
        s.text("kids.instructions")
    (tmp_path / "config/family.md").write_text("- no sweets\n")
    assert s.text("kids.instructions") == "- no sweets" and s.text("owner.instructions") == ""


def test_voice_check_never_opens_by_mistake(world, make):
    assert make("[speaker]\ncheck = true\n").str("speaker.check") == "on"
    with pytest.raises(ValueError, match="speaker.check"):
        world(VOICE_SPEAKER="onn")


@pytest.mark.parametrize("value,ready", [("on", True), ("off", False), ("", False)])
def test_kids_mode_is_off_unless_switched_on(world, value, ready):
    """A brain that is ready is not enough."""
    assert world(VOICE_KIDS=value).kids.brain_ready() is ready


def test_owner_gets_own_rules_and_a_hint_to_the_diary(world, tmp_path):
    (tmp_path / "config").mkdir()
    (tmp_path / "config/me.md").write_text("- call me captain")
    text = world(KISTE_OWNER_INSTRUCTIONS="me.md").owner.instructions
    assert text.startswith("Alex spricht") and text.endswith("- call me captain\n") and str(tmp_path / "kids") in text


def test_example_shows_every_setting():
    """Uncommented, the example is valid and names exactly the settings the code asks for."""
    text = (ROOT / "config.example/kiste.toml").read_text()
    lines = [re.sub(r"^# (?=\w+ = )", "", line) for line in text.splitlines()]
    known = set(settings_module._flat(tomllib.loads("\n".join(lines))))
    asked = {k for f in [*(ROOT / "kiste").rglob("*.py"), ROOT / "speaker.py"]
             for k in re.findall(r'\b(?:s|settings|_settings)\.(?:str|int|float|on|path|text)\("([a-z_.]+)"', f.read_text())}
    secrets = {"token", "claude_container.token", "openai_compatible.key", "dictation.key"}
    assert known - {"access_points.aabbccddeeff"} == asked - secrets | {"extensions", "data"} | {f"box.{x}" for x in SETTINGS}
    assert set(OLD_NAMES) <= asked | {"extensions", "data"}


def test_settings_for_the_box(tmp_path):
    def box(toml, **env):
        (tmp_path / "config").mkdir(exist_ok=True)
        (tmp_path / "config/kiste.toml").write_text(f"[box]\n{toml}\n")
        s = Settings(env, tmp_path)
        return settings_for_box(s), s.unknown()

    assert box("") == ({}, []) and box("sleep_after = 30\nroam_below = -65")[0] == {"sleep_after": 30, "roam_below": -65}
    assert box("sleep_after = 30", KISTE_BOX_SLEEP_AFTER="45")[0] == {"sleep_after": 45}
    assert box("sleep_afer = 30") == ({}, ["box.sleep_afer"])
    for wrong in ("sleep_after = 5", 'sleep_after = "soon"', "sleep_after = 30.5", "sleep_after = true"):
        with pytest.raises(ValueError, match="box.sleep_after .* 20 to 3600"):
            box(wrong)


# ------------------------------------------------------------------ languages

@pytest.mark.parametrize("lang", [de, en], ids=lambda m: m.CODE)
def test_language_is_complete(lang):
    from datetime import datetime
    assert registry.language(Settings({"KISTE_LANGUAGE": lang.CODE})) is lang
    now = datetime(2026, 1, 9, 14, 30)
    for text in (lang.owner_prompt("Alex", True), lang.owner_prompt("Alex", False), lang.TALK_ONLY, lang.diary_hint("Alex", "/d"), lang.about_the_kiste("Alex", "/k"), lang.late_note("Alex", now, now.date()),
                 lang.late_questions("Alex", [(now, "q1"), (now, "q2")], now.date()), lang.missed_recordings([now], now.date()), lang.missed_recordings([now] * 9, None),
                 lang.interrupted_note("Alex", "rest"), lang.CONVERSATION_TITLE.format(now=now)):
        assert text and "{" not in text and "None" not in text
    assert len(lang.owner_prompt("Alex", True)) > len(lang.owner_prompt("Alex", False)) and "rest" in lang.interrupted_note("Alex", "rest")
    assert all(x in lang.with_history((("q1", "a1"), ("q2", "a2")), "now") for x in ("q1", "a1", "q2", "a2", "now"))
    assert lang.NEW_PHRASE.match(lang.NEW_CONVERSATION) and set(lang.QUOTA_LABELS) == set(de.QUOTA_LABELS)


@pytest.mark.parametrize("said,rest", [("New conversation. What time is it?", "What time is it?"), ("Okay, new topic", ""),
                                       ("Let's start a new chat, hello", "hello"), ("New shoes are nice", None)])
def test_new_conversation_in_english(said, rest):
    m = en.NEW_PHRASE.match(said)
    assert (said[m.end():] if m else None) == rest


def test_sentences_in_english():
    from kiste.speech import split_sentences
    assert split_sentences("Dr. Miller is here. No. That is wrong. It is No. 5.", en) == [
        "Dr. Miller is here.", "No.", "That is wrong.", "It is No. 5."]


def test_own_language(tmp_path):
    folder = tmp_path / "xx"
    folder.mkdir()
    s = Settings({"KISTE_EXTENSIONS": str(tmp_path), "KISTE_LANGUAGE": "xx"})
    (folder / "language.py").write_text("from kiste.lang.en import *\nfrom kiste.lang.en import numbers_to_words\nCODE = 'xx'\n")
    assert registry.language(s).CODE == "xx"
    (folder / "language.py").write_text("CODE = 'xx'\n")
    with pytest.raises(TypeError, match="FAILED.*goes_on"):
        registry.language(s)
    for bad in ("../de", "zz"):
        with pytest.raises(ValueError):
            registry.language(Settings({"KISTE_LANGUAGE": bad}))


# ------------------------------------------------------------------ nothing personal

@pytest.mark.parametrize("zone,rule", [("Europe/Berlin", "CET-1CEST,M3.5.0,M10.5.0/3"), ("America/New_York", "EST5EDT,M3.2.0,M11.1.0"),
                                       ("Asia/Kolkata", "IST-5:30"), ("Asia/Dubai", "<+04>-4"), ("Nowhere/Land", ""), ("../../../etc/passwd", "")])
def test_time_zone_for_the_box(monkeypatch, zone, rule):
    """The clock of the box once ran on Central European time everywhere."""
    from kiste.settings import timezone_rule
    monkeypatch.setenv("TZ", zone)
    assert timezone_rule() == rule


def private_words():
    """Your names, places and networks, one pattern a line, in config/private-words.txt: that file stays out of Git, this one
    does not."""
    f = ROOT / "config/private-words.txt"
    return [w for w in f.read_text().splitlines() if w.strip()] if f.exists() else []


def test_nothing_personal_in_the_server():
    """Names, folders and addresses belong in config/."""
    personal = re.compile("|".join([r"/home/(?!kid\b)\w", r"192\.168\.\d+\.\d+", *private_words()]), re.I)
    files = [*(ROOT / "kiste").rglob("*.py"), *(ROOT / "kiste").rglob("*.txt"), *(ROOT / "config.example").iterdir(),
             ROOT / "app.py", ROOT / "speaker.py", ROOT / "voice-resume"]
    found = [f"{f.relative_to(ROOT)}: {m[0]}" for f in files for m in personal.finditer(f.read_text())]
    assert not found


def test_nobody_is_named_in_the_repository():
    """No exception for this file: it once held the names it was looking for. Only who owns the copyright has to be named,
    in the two texts about the license."""
    if not private_words():
        pytest.skip("no config/private-words.txt")
    names = re.compile("|".join(private_words()), re.I)
    listed = subprocess.run(["git", "ls-files", "-co", "--exclude-standard"], cwd=ROOT, capture_output=True, text=True,
                            check=True).stdout.split("\n")
    found = [n for n in listed if names.search(n)]
    for name in listed:
        if not name or not (ROOT / name).is_file():
            continue
        try:
            lines = (ROOT / name).read_text().splitlines()
        except UnicodeDecodeError:
            continue
        found += [f"{name}:{n}: {m[0]}" for n, line in enumerate(lines, 1)
                  for m in names.finditer(line) if "Copyright (C)" not in line and name not in ("CLA.md", "COMMERCIAL.md")]
    assert not found
