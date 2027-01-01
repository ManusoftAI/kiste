"""The real app, a real server: what somebody does with it, from the key to the sound."""
import json
import re
import signal
import subprocess
import time

import pytest

from conftest import TOKEN, until

TALK, DICTATE = "ctrl+alt+k", "ctrl+alt+d"
LONG = [f"Satz Nummer {n}, der eine ganze Weile dauert, damit man dazwischen etwas tun kann." for n in range(1, 7)]


def talk(app, says="Wie ist das Wetter?", keys=TALK, seconds=1.2):
    """Hold the key, speak, let go."""
    (app.server.ctl / "says").write_text(says)
    app.keys("keydown", keys)
    app.state("listening")
    app.say(seconds)
    app.keys("keyup", keys)


def asked(app, n=-1):
    """What the agent got to read."""
    it = app.server.notes("agent")[n]
    return it.get("asked") or it["argv"][-1]


# ------------------------------------------------------------------ asking

def test_a_question_from_the_key_to_the_sound(app):
    app.server.reply("Heute scheint die Sonne, morgen kommt der Regen und übermorgen wieder die Sonne.")
    talk(app)
    v = app.state("speaking")
    assert v["question"] == "Wie ist das Wetter?" and v["answer"][0].startswith("Heute scheint")
    assert app.loudness() > 0.01, "it can be heard"
    app.state("done")
    assert "Sonne" in app.text("#answer") and "Wie ist das Wetter?" in asked(app)
    until(lambda: app.loudness() < 0.001)
    assert TOKEN not in app.log()


def test_with_the_mouse_a_short_click_goes_on_listening(app):
    app.mouse(240, 190, "click", "1")
    v = app.state("listening")
    app.say(1.0)
    assert until(lambda: app.view["latched"]) and not v["dictation"]
    app.mouse(240, 190, "click", "1")
    assert app.state("done", "speaking")["answer"][0] == "Gut."


def test_nothing_said_and_thrown_away(app):
    app.mouse(240, 190, "click", "1")
    app.state("listening")
    app.keys("key", "Escape")
    app.state("ready")
    assert not app.server.notes("agent")


def test_pause_mute_and_stop(app):
    app.server.reply(*LONG)
    talk(app)
    app.state("speaking")
    app.click("#pause")
    until(lambda: app.view["paused"] and app.loudness() < 0.001)
    app.click("#pause")
    until(lambda: not app.view["paused"] and app.loudness() > 0.01)
    app.click("#mute2")
    until(lambda: app.view["muted"])
    assert json.loads((app.config / "settings.json").read_text())["muted"]
    until(lambda: app.loudness() < 0.001)
    app.click("#mute2")
    until(lambda: not app.view["muted"])
    app.server.reply(*LONG, {"wait": "never"})
    talk(app)
    until(lambda: app.view["answer"])
    app.ask("act", what="stop")
    app.state("done", "ready")
    app.ask("act", what="new")
    until(lambda: app.view["new"])
    app.ask("act", what="nonsense")


def test_the_sound_system_starts_anew_in_the_middle_of_an_answer(app):
    """The speaker that was open only fails from then on. It does not wait for it for ever: the answer can be read, the next one is heard again."""
    app.server.reply(*LONG)
    talk(app)
    app.state("speaking")
    app.run("pactl", "exit")
    app.run("bash", "/desk/home/sound.sh")
    v = app.state("done", "error", seconds=30)
    assert v["error"] in ("", "speaker") and v["answer"] == LONG
    talk(app)
    assert app.state("speaking")["answer"][0] == "Gut."
    assert app.loudness() > 0.01


def test_the_server_goes_away_and_the_question_is_not_lost(app):
    app.server.kill(signal.SIGKILL)
    talk(app)
    v = app.state("error", seconds=40)
    assert v["error"] == "unreachable" and v["unsent"] and app.js("return document.querySelector('#again').classList.contains('on')")
    app.server.start()
    app.click("#again")
    assert app.state("done", "speaking")["answer"][0] == "Gut."


def test_children_are_answered_like_children(app):
    app.server.reply("Weil die Luft das blaue Licht streut.")
    app.click("#modes button", 0)
    app.ask("kids", on=True)
    talk(app, "Warum ist der Himmel blau?")
    app.state("done")
    assert app.server.notes("agent")[-1]["who"] == "docker"
    assert app.ask("conversations", kids=True) is not None
    app.ask("kids", on=False)


# ------------------------------------------------------------------ dictating

def test_a_dictation_and_its_list(app):
    app.click("#modes button", 1)
    talk(app, "Hallo Anna ich komme später", keys=DICTATE)
    v = app.state("done", "error")
    kept = app.ask("dictations")["dictations"]
    assert len(kept) == 1 and "Anna" in kept[0]["text"], v
    app.click("#list")
    until(lambda: "Anna" in app.text(".said"))
    app.click(".text button", 1)   # into the program in front: not on this system, so it is only copied
    until(lambda: app.js("return document.querySelector('.text .good, .text .bad')?.textContent"))
    app.click(".text button", 2)
    app.click(".sure")
    until(lambda: not app.js("return document.querySelectorAll('.text').length"))
    assert app.ask("dictations")["dictations"] == [] and app.ask("forget_dictation", id="gone") is False


def test_dictated_here_written_on_another_computer(app):
    """The other computer waits for a text, as this app does on a Mac or on Windows."""
    import threading
    got = {}

    def other():
        while "text" not in got:
            seat = app.server.get("/api/cursor?idle=0&device=buero&wait=5")[2]
            if isinstance(seat, dict) and seat.get("id"):
                got.update(app.server.request("POST", f"/api/cursor/{seat['id']}")[2])
                app.server.request("POST", f"/api/cursor/{seat['id']}/done", b'{"fine": true}', {"Content-Type": "application/json"})
    threading.Thread(target=other, daemon=True).start()
    until(lambda: app.ask("computers"))
    name = app.ask("computers")[0]
    app.ask("dictate_to", name=name)
    until(lambda: app.view["to"] == name)
    talk(app, "Der Zaun ist fertig", keys=DICTATE)
    until(lambda: got.get("text"))
    assert "Zaun" in got["text"]
    app.state("done")


# ------------------------------------------------------------------ meetings

def test_a_meeting_arrives_at_the_server(app):
    app.click("#modes button", 2)
    app.mouse(240, 190, "click", "1")
    until(lambda: app.ask("meeting")["phase"] == "recording")
    app.say(2.0)
    until(lambda: app.ask("meeting")["seconds"] >= 2)
    app.mouse(240, 190, "mousedown", "1")   # it has to be held
    until(lambda: app.ask("meeting")["phase"] != "recording")
    app.run("xdotool", "mouseup", "1")
    listing = until(lambda: (now := app.ask("meetings"))["online"] and now["meetings"] and now)
    assert len(listing["meetings"]) == 1
    here = until(lambda: list(app.server.data.rglob("*.wav")) or list(app.server.data.rglob("meetings/**/*.*")))
    assert here


# ------------------------------------------------------------------ what can be asked for by voice

@pytest.mark.parametrize("says, page", [("Öffne die Einstellungen", "settings"), ("Öffne die Meetings", "recordings"), ("Zeig meine Diktate", "show_texts")])
def test_opened_by_voice(app, says, page):
    talk(app, says)
    until(lambda: not app.js("return document.querySelector('#settings').hidden"))
    assert not app.server.notes("agent"), "that needs no agent"


def test_a_meeting_by_voice(app):
    talk(app, "Starte ein Meeting")
    until(lambda: app.ask("meeting")["phase"] == "recording")
    app.ask("record", on=False)
    until(lambda: app.ask("meeting")["phase"] != "recording")


# ------------------------------------------------------------------ conversations

def test_older_conversations(app):
    app.server.reply("Am Sonntag.")
    talk(app, "Wann kommt Anna?")
    app.state("done")
    first = until(lambda: app.ask("conversations", kids=False)["conversations"])[0]
    turns = app.ask("conversation", id=first["id"], kids=False)["turns"]
    assert turns[0]["answer"] == "Am Sonntag."
    app.ask("read_again", job=turns[0]["job"])
    assert app.state("speaking")["answer"] == ["Am Sonntag."]
    app.state("done")
    app.ask("act", what="home")
    assert app.ask("go_on", id=first["id"], kids=False) is True and app.ask("go_on", id="gone", kids=False) is False
    talk(app, "Und wer noch?")
    app.state("done")
    assert "--resume" in app.server.notes("agent")[-1]["argv"]


# ------------------------------------------------------------------ servers

def test_the_first_start(desk, server):
    """Nothing is there: it can be set up, or the connection is pasted. A wrong one is not taken."""
    (desk.home / "bin").mkdir()
    terminal = desk.home / "bin/x-terminal-emulator"
    terminal.write_text('#!/bin/bash\ncat "$2" > /desk/terminal\n')
    terminal.chmod(0o755)
    desk.start()
    until(lambda: not desk.js("return document.querySelector('#settings').hidden"))
    desk.click("#page .do.main")
    started = desk.home.parent / "terminal"
    until(lambda: started.exists() and "KISTE_FROM_APP=1" in started.read_text())
    terminal.unlink()
    assert "error" in desk.ask("install")
    for text, error in (("nonsense", "link"), (f"{server.url}#wrong", "token"), ("http://127.0.0.1:9#x", "unreachable")):
        assert desk.ask("set_server", at=None, name="", place="home", text=text) == {"error": error}
    assert desk.ask("servers") == [[], 0] and desk.ask("usage", fresh=False) is None
    desk.click("#page .do", 0)
    until(lambda: desk.js("return document.querySelector('#page input')?.type") == "password")
    desk.js("document.querySelector('#page input').value = arguments[0]; document.querySelector('#page .do.main').click()", server.link)
    until(lambda: desk.js("return servers.length"))
    settings = desk.config / "settings.json"
    assert settings.stat().st_mode & 0o077 == 0, "nobody else can read the token"
    assert server.url in settings.read_text() and TOKEN not in json.dumps(desk.ask("servers"))


def test_connected_while_it_runs(desk, server):
    desk.start()
    desk.config.mkdir(parents=True, exist_ok=True)
    (desk.config / "connect.json").write_text(json.dumps({"name": "Büro", "place": "work", "link": {"url": server.url, "token": TOKEN}}))
    until(lambda: desk.js("return servers.length"))
    assert desk.ask("servers")[0][0]["name"] == "Büro" and not (desk.config / "connect.json").exists()


def test_two_servers(app):
    other = {"at": None, "name": "Zweiter", "place": "work", "text": app.server.link}
    assert app.ask("set_server", **other) is None
    assert [s["name"] for s in app.ask("servers")[0]] == ["", "Zweiter"] and app.ask("servers")[1] == 1
    assert app.ask("set_server", at=1, name="Umbenannt", place="cloud", text=" ") is None, "without a new connection the old one stays"
    app.js("return load()")
    app.click("#open")
    app.click(".tile", 0)
    until(lambda: app.js("return document.querySelectorAll('.item .good').length") == 2)
    app.click(".item", 0)
    until(lambda: app.ask("servers")[1] == 0)
    talk(app, "Wechsle zum Server Umbenannt")
    until(lambda: app.ask("servers")[1] == 1)
    app.ask("remove_server", at=1)
    app.ask("use_server", at=7)
    assert len(app.ask("servers")[0]) == 1 and app.ask("reachable", at=0) and not app.ask("reachable", at=5)
    assert app.ask("server_version", at=0)
    assert app.ask("usage", fresh=True)["limits"] is not None


# ------------------------------------------------------------------ settings and the window

def test_settings_are_kept(app):
    p = app.ask("page")
    assert p["shortcut"] == "Control+Alt+KeyK" and p["from_box"] is None and any(p["microphones"]) and any(p["speakers"])
    def pulse(which):
        return next(i for i, _ in p[which] if "pulse" in i.lower())
    for command, args in (("chime", {"on": False}), ("correct", {"on": False}), ("on_top", {"on": True}), ("to_tray", {"on": True}),
                          ("choose", {"devices": {"microphone": pulse("microphones"), "speaker": pulse("speakers")}})):
        app.ask(command, **args)
    assert app.ask("from_box", on=True) is True
    assert app.ask("call_it", name="Mein Büro!") == "meinbüro", "one word that can be said"
    assert app.ask("autostart", on=True) is True and list((app.home / ".config/autostart").glob("*.desktop"))
    assert app.ask("autostart", on=False) is False
    kept = app.ask("page")
    assert (kept["chime"], kept["correct"], kept["on_top"], kept["to_tray"]) == (False, False, True, True)
    app.end()
    app.start()
    again = app.ask("page")
    assert all(again[k] == kept[k] for k in ("chime", "correct", "on_top", "to_tray", "devices", "called"))
    talk(app)   # with the chosen devices
    assert app.state("done", "speaking")["answer"]


def test_another_key(app):
    assert app.ask("shortcut", which="shortcut", keys="Control+Alt+KeyJ") is True
    assert app.ask("shortcut", which="shortcut", keys="Control+Alt+KeyJ") is True, "the same again"
    assert app.ask("shortcut", which="dictate", keys="Control+Alt+KeyJ") is False, "it is our other one"
    assert app.ask("shortcut", which="dictate", keys="F9") is True
    app.keys("keydown", TALK)
    time.sleep(0.3)
    app.keys("keyup", TALK)
    assert app.view["state"] == "ready", "the old one is free again"
    talk(app, keys="ctrl+alt+j")
    app.state("done")
    app.keys("key", "F9")
    assert app.state("error")["error"] == "system", "nothing can be written into other programs here, and it says so"


def test_the_window_goes_and_comes_back(app):
    app.click("#shut")
    until(lambda: not app.window())
    talk(app)   # the keys work without it
    app.state("done")
    app.run("env", f"DBUS_SESSION_BUS_ADDRESS={(app.home / 'bus').read_text().strip()}", "/app/kiste-desktop")
    until(app.window)   # started a second time: that shows the first one
    app.ask("to_tray", on=True)
    app.run("xdotool", "windowminimize", app.window())
    until(lambda: not app.window())
    app.ask("to_tray", on=False)


def test_the_menu_beside_the_clock(app):
    """As the panel of the system does it: over D-Bus."""
    def menu(method, *args):
        done = subprocess.run(["docker", "exec", "-e", f"DBUS_SESSION_BUS_ADDRESS={(app.home / 'bus').read_text().strip()}", app.name, "gdbus", "call", "--session", "--timeout", "3",
                               "--dest", owner, "--object-path", "/org/ayatana/NotificationItem/tray_icon_tray_app_kiste/Menu", "--method", f"com.canonical.dbusmenu.{method}", "--", *args],
                              capture_output=True, text=True)
        return done.stdout
    for owner in (f":1.{n}" for n in range(1, 10)):
        if items := dict((name, n) for n, name in re.findall(r"\((\d+), \{'label': <'([^']+)'>", menu("GetLayout", "0", "-1", "[]"))):
            break
    assert list(items) == app.js("return [L.open, L.fresh, L.quit]"), "in the language of the window"
    open_, new, quit_ = items.values()
    app.click("#shut")
    until(lambda: not app.window())
    menu("Event", open_, "clicked", "<0>", "0")
    until(app.window)
    menu("Event", new, "clicked", "<0>", "0")
    until(lambda: app.view["new"])
    menu("Event", quit_, "clicked", "<0>", "0")
    until(lambda: not app.running())
    app.session = ""


def test_dragging_it(app):
    before = app.run("xdotool", "getwindowgeometry", app.window())
    app.mouse(150, 20, "mousedown", "1")
    for n in range(8):
        app.run("xdotool", "mousemove_relative", "--", "10", "6")
        time.sleep(0.05)
    app.run("xdotool", "mouseup", "1")
    until(lambda: app.run("xdotool", "getwindowgeometry", app.window()) != before)


def test_who_writes_in_a_field_can_still_write_elsewhere(app):
    """A field that was left open must not fetch the keyboard back from the program somebody clicks on next."""
    app.run("bash", "-c", "xev -geometry 200x150+560+400 -event focus > /dev/null 2>&1 &")
    other = until(lambda: app.run("bash", "-c", "xdotool search --onlyvisible --name 'Event Tester' || true").strip())
    in_front = lambda: app.run("xdotool", "getwindowfocus").strip()
    app.js("open_page(edit)")
    until(lambda: app.js("return document.activeElement.tagName") == "INPUT")
    app.run("xdotool", "windowactivate", "--sync", app.window())
    app.run("xdotool", "mousemove", "660", "480", "click", "1")
    until(lambda: in_front() == other)
    time.sleep(0.6)
    assert in_front() == other, "it stays there"
    assert app.js("return document.activeElement.tagName") == "INPUT", "the field waits for the next click"


def test_what_is_inserted_from_the_list(app):
    assert app.ask("insert", text="Hallo") is False, "it says that it could not, and does not wait for ever"
    assert app.ask("page")["version"], "and everything else goes on"
    assert app.ask("copy", text="x") is False and app.ask("insert_there", id="gone", to="nobody") is False
    app.ask("about", what="meetings:x")
    until(lambda: app.view["about"] == "meetings:x")
    app.ask("about", what=None)
    until(lambda: not app.view["about"])
    app.ask("typing", on=True)
    app.ask("typing", on=False)
    app.ask("frame", what="minimise")


def test_microphone_that_says_nothing(app):
    app.keys("keydown", TALK)
    app.state("listening")
    time.sleep(0.4)
    app.keys("keyup", TALK)
    app.state("ready", "error", "done", "thinking", "speaking")
