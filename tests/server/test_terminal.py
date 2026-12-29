"""How the commands look and ask, in a real (pseudo) terminal."""
import os
import pty
import re
import select
import subprocess
import sys
import termios
import time

import pytest

from conftest import ROOT
from kiste import terminal

UP, DOWN = "\x1b[A", "\x1b[B"


def play(code, *steps, cmd=None, seconds=20, **env):
    """Runs code in a terminal. steps are (wait for this text, then type that). Returns everything shown."""
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(ROOT)
        base = {k: v for k, v in os.environ.items() if k not in ("NO_COLOR", "COLORTERM")}
        os.execve(cmd[0] if cmd else sys.executable, cmd or [sys.executable, "-c", "from kiste.terminal import *\n" + code],
                  {**base, "TERM": "xterm-256color", "LANG": "C.UTF-8", "LC_ALL": "C.UTF-8", **env})
    shown, seen, steps, end = b"", 0, list(steps), time.monotonic() + seconds
    while time.monotonic() < end:
        if select.select([fd], [], [], 0.05)[0]:
            try:
                data = os.read(fd, 4096)
            except OSError:
                break
            if not data:
                break
            shown += data
        text = shown.decode(errors="replace")
        if steps and (at := text.find(steps[0][0], seen)) >= 0:
            seen = at + len(steps[0][0])
            listening = time.monotonic() + 5   # only then: what is typed before gets thrown away, on a busy computer that took longer
            while termios.tcgetattr(fd)[3] & termios.ICANON and time.monotonic() < listening:
                time.sleep(0.02)
            time.sleep(0.05)
            os.write(fd, steps.pop(0)[1].encode())
    else:
        os.kill(pid, 9)
    os.close(fd)
    os.waitpid(pid, 0)
    assert not steps, f"never came: {steps[0][0]!r} in {shown.decode(errors='replace')!r}"
    return shown.decode(errors="replace")


COLOURS = 'ask = Ask(False)\ngot = ask.choice("Which one? Take your time", [("r", "Red"), ("g", "Green", "like grass"), ("b", "Blue")], "g")\nprint("GOT", got)'


@pytest.mark.parametrize("keys,got", [("\n", "g"), (DOWN + "\n", "b"), (UP + UP + "\n", "b"), ("\x1bOA\r", "r"), ("3\n", "b"), ("9x\n", "g")])
def test_choose_with_the_keys(keys, got):
    assert f"GOT {got}" in play(COLOURS, ("Blue", keys))


@pytest.mark.parametrize("keys,got", [("\n", "False"), ("j", "True"), ("y", "True"), ("n", "False"), (UP + "\n", "True")])
def test_yes_or_no(keys, got):
    assert f"GOT {got}" in play('print("GOT", Ask(False).on("Really?", False))', ("No", keys))


def test_ctrl_c_leaves_a_working_terminal():
    code = 'import termios\nbefore = termios.tcgetattr(0)\ntry:\n    Ask(False).on("Really?")\nexcept KeyboardInterrupt:\n    print("SAME", termios.tcgetattr(0) == before)'
    shown = play(code, ("No", "\x03"))
    assert "SAME True" in shown and shown.rindex("\x1b[?25h") > shown.rindex("\x1b[?25l")


def test_a_typing_error_comes_back_with_arrow_up(tmp_path):
    """Asked again right away, the question itself only once."""
    code = '''def check(x):
    if x.startswith("/Useers"): raise Stop("There is no /Useers")
    return x, ""
print("GOT", Ask(False).text("Which folder?", "/tmp", check))'''
    shown = play(code, ("> ", "/Useers\n"), ("arrow up", UP + "\x7f" * 7 + "/Users\n"))
    assert "GOT /Users" in shown and shown.count("Which folder?") == 1


def test_tab_completes_a_folder(tmp_path):
    (tmp_path / "my notes").mkdir()
    (tmp_path / "my file").write_text("")
    assert f"GOT {tmp_path}/my notes/" in play('print("GOT", Ask(False).text("Where?", folder=True))', ("> ", f"{tmp_path}/my\t\n"))


def test_plain_text_where_it_has_to_be(capsys):
    code = 'say("Part"); print(mark(True), paint("x", "red"))\nwith busy("Wait"): pass\nwith talking("Question", "Answer"): pass'
    for env in ({"NO_COLOR": "1"}, {"TERM": "dumb"}):
        assert "\x1b" not in play(code, **env) and "Answer" in play(code, **env)
    piped = subprocess.run([sys.executable, "-c", "from kiste.terminal import *\n" + code], capture_output=True, text=True, cwd=ROOT).stdout
    assert piped == "\n== Part\nok x\nWait\nAnswer\n"


def test_in_german():
    shown = play("""speak("de")
def fits(x):
    if x == "bad": raise Stop("You may not write in /root")
    return x, ""
a = Ask(False)
print("GOT", a.on("Start it together with the computer?"), a.text("Which model?", "", fits), a.choice("Where is this computer?", [("h", "At home"), ("x", "My own")], "h"))
wrong("curl failed. Run kiste setup again, it goes on where it stopped")""", ("Zusammen mit dem Computer starten?", "j"), ("Welches Modell?", "bad\n"),
                 ("In /root darfst du nicht schreiben", "good\n"), ("Zuhause", DOWN + "\n"))
    assert "GOT True good x" in shown and "My own" in shown and "FEHLER:" in shown and "curl ist fehlgeschlagen. Starte kiste setup noch einmal" in shown


def test_what_is_put_in_stays_as_it_is():
    terminal.speak("de")
    assert terminal.tr("Password of Voice (goes to the box only)") == "Passwort von Voice (geht nur an die Kiste)"
    assert terminal.tr("There is no /a {} b yet, it would be new.") == "/a {} b gibt es noch nicht, der Ordner wäre neu."
    assert terminal.tr("The address does not know a, but b, c.") == "Die Adresse kennt a nicht, aber b, c."
    assert terminal.tr("There is a {} and b") == "There is a {} and b"
    assert terminal.tr("The box did not accept it ({}: x)") == "Die Kiste hat es nicht angenommen ({}: x)"
    assert terminal.tr("(1|2") == "(1|2"


@pytest.mark.parametrize("env, language", [({"LANG": "de_DE.UTF-8"}, "de"), ({"LANG": "de_DE.UTF-8", "LC_ALL": "en_GB.UTF-8"}, "en"), ({}, "en")])
def test_language_of_the_computer(monkeypatch, env, language):
    for k in ("LC_ALL", "LC_MESSAGES", "LANG"):
        monkeypatch.delenv(k, raising=False)
    for k, v in env.items():
        monkeypatch.setenv(k, v)
    assert terminal.system_language() == language


def test_the_box_has_straight_edges():
    shown = play('with talking("What is the capital of France?", "Paris. " * 60): pass')
    lines = [x for x in re.sub(r"\x1b\[[0-9;?]*[A-Za-z]", "", shown).replace("\r", "").splitlines() if x.strip()]
    assert len({len(x) for x in lines[:12]}) == 1 and "…" in shown


def test_nothing_is_cut_off_while_waiting():
    """"Open Settings, Setup on it" was, and that was what one had to do."""
    for file in (ROOT / "kiste").glob("*.py"):
        for text in re.findall(r'busy\("([^"]*)"\)', file.read_text()):
            assert len(text) <= 80 - 34, f"{file.name}: {text}"


# ------------------------------------------------------------------ install.sh

HEAD = (ROOT / "install.sh").read_text().rpartition('main "$@"')[0]


def test_installer_in_a_terminal(tmp_path):
    def run(rest):
        file = tmp_path / "x.sh"
        file.write_text(HEAD + rest)
        return play("", cmd=["/bin/bash", str(file)])
    good = run('looks Linux; banner; work "Packages" sh -c "echo secret chatter; sleep 0.3"; echo END')
    assert "▀█▄▄▄█▀" in good and "✓" in good and "chatter" not in good and "END" in good
    bad = run('looks Linux; work "Packages" sh -c "echo no room left; exit 3"; echo END')
    assert "no room left" in bad and "Packages: that did not work" in bad and "END" not in bad


def test_names_before_special_characters_have_braces():
    """bash 3.2 on a Mac takes the first byte of "…" for a part of the name."""
    assert not re.search(r"\$[A-Za-z_]+[^\x00-\x7f]", HEAD)
    assert terminal.STYLES["orange"] in HEAD
