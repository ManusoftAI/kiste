"""kiste setup: asks everything it has to know, then sets up the server. Run it again to change an answer, what you have
stays. Without questions: --yes takes the suggestions, options say otherwise.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import platform
import re
import secrets
import shutil
import socket
import subprocess
import sys
import tarfile
import tempfile
import time
import zipfile
from pathlib import Path
from urllib.parse import urlparse

from . import registry, service, version
from .agent_setup import about_folder, run
from .client import Client
from .settings import PYTHON, ROOT, WINDOWS, Settings, read_env
from .terminal import Ask, Stop, busy, mark, paint, say, show, speak, system_language, talking, tr, wrong

PIPER = {"de": "de_DE-thorsten-medium", "en": "en_US-lessac-medium"}
POCKET_VOICES = {"de": "azelma", "en": ""}
POCKET = "https://github.com/kyutai-labs/pocket-tts/releases/download/v4.0.1"
POCKET_FILE = "pocket-tts-3.3.0-{}"
GB = 1 << 30


# ------------------------------------------------------------------ files

def put(text: str, key: str, value) -> str:
    """Set one value in kiste.toml. Everything else stays as it is, comments as well."""
    table, _, name = key.rpartition(".")
    line = f"{name} = {json.dumps(value, ensure_ascii=False)}"   # text, numbers, true and false are the same in TOML
    lines = text.splitlines()
    first = 0
    if table:
        first = next((i + 1 for i, x in enumerate(lines) if re.match(rf"\[{re.escape(table)}\]", x)), 0)
        if not first:
            return text.rstrip("\n") + f"\n\n[{table}]\n{line}\n"
    last = next((i for i in range(first, len(lines)) if lines[i].startswith("[")), len(lines))
    for mark in ("", r"#\s*"):   # it is set already, or stands there as a comment with its default
        for i in range(first, last):
            if m := re.match(rf"""{mark}{re.escape(name)}\s*=\s*("(?:\\.|[^"\\])*"|'[^']*'|[^\s#]+)(\s*#.*)?$""", lines[i]):
                lines[i] = line + (m[2] or "")
                return "\n".join(lines) + "\n"
    lines[first:first] = [line]
    return "\n".join(lines) + "\n"


def write(file: Path, text: str, mode: int = 0o644) -> None:
    """Never half a file, and a secret one is never readable for others, not even for a moment."""
    tmp = file.with_name(file.name + ".tmp")
    tmp.unlink(missing_ok=True)
    with os.fdopen(os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_EXCL, mode), "w", encoding="utf-8") as f:
        f.write(text)
    tmp.replace(file)


def put_env(file: Path, name: str, value: str) -> None:
    lines = [x for x in (file.read_text(encoding="utf-8").splitlines() if file.exists() else []) if not x.startswith(f"{name}=")]
    write(file, "\n".join([*lines, f"{name}={value}"]) + "\n", 0o600)


# ------------------------------------------------------------------ what is there

def memory_gb() -> float:
    if WINDOWS:
        from .windows import memory_gb
        return memory_gb()
    return os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") / GB


def address(port: int) -> str:
    """How the box reaches this computer. A name survives a new IP address, but only works if somebody answers for it."""
    host = ""
    if sys.platform == "darwin":
        host = subprocess.run(["scutil", "--get", "LocalHostName"], capture_output=True, text=True).stdout.strip()
    elif WINDOWS or Path("/run/avahi-daemon/socket").exists():
        host = socket.gethostname().partition(".")[0]
    if host:
        return f"http://{host}.local:{port}"
    return number(port) or f"http://<address of this computer>:{port}"


def number(port: int) -> str:
    """The same without a name, "" without a network. Not every network and not every Windows finds a name."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.connect(("192.0.2.1", 9))   # sends nothing, only asks which way it would go
            return f"http://{s.getsockname()[0]}:{port}"
        except OSError:
            return ""


def reachable(ask: Ask, port: int) -> None:
    """Only Windows asks an administrator before other devices may in."""
    if not WINDOWS:
        return
    from . import windows
    if not windows.firewall_open(port) and not ask.yes and ask.on(
            "May the box, your phone and other computers reach this one? Then please say yes when Windows asks right after this. It only opens the "
            "firewall for devices in your own network") and not windows.open_firewall(port):
        show("That did not work, so for now only this computer reaches the server. Try again with:  kiste connect")


# ------------------------------------------------------------------ questions

def choose_brain(ask: Ask, o, now: Settings) -> dict:
    """Who answers: every adapter says itself what it finds, and what else it has to know."""
    setups = registry.setups(now)
    known = [*registry.available("brain", now), *(name for x in setups.values() for name in x.names)]
    if o.brain and o.brain not in known:
        raise Stop(f"--brain {o.brain} does not exist, only: {', '.join(known)}")
    if o.program and not shutil.which(o.program):
        raise Stop(f"--program {o.program} is not a program")
    if o.folder:
        about_folder(o.folder)
    with busy("Looking who is there to answer"):
        offers = sorted((offer for x in setups.values() for offer in x.offers()), key=lambda offer: offer.order)
    options = [(x.name, x.title, x.note) for x in offers]
    if (mine := now.str("brain")) and mine not in [x.name for x in offers]:
        options.append((mine, mine, "as it is now"))
    ready = [x.name for x in offers if x.ready]   # suggest what is there before something has to be installed
    if ask.yes and not (o.brain or mine or ready):
        raise Stop("No language model found. Install one of these, or say where one is:\n" + "\n".join(f"  {x.hint}" for x in setups.values()))
    brain = o.brain or ask.choice("Who answers?", options, mine or [*ready, options[0][0]][0])
    setup = setups.get(brain) or next((x for x in setups.values() if brain in x.names), None)
    return setup.questions(ask, o, now, brain) if setup else {"brain": brain}


def questions(ask: Ask, o, now: Settings) -> dict:
    """All answers as settings. Everything is asked here at the beginning, after that nobody has to wait."""
    language = o.language or ask.choice("Which language do you speak with it?", [("en", "English"), ("de", "Deutsch")],
                                        now.str("language") or ("de" if system_language() == "de" else "en"))
    if language not in PIPER:
        raise Stop("--language en or de. How to add another one: docs/extend.md")
    speak(language)
    name = ask.text("How should it call you?", now.str("owner.name"), given=o.name)
    place = o.place or ask.choice("Where is this computer?", [
        ("home", "At home"), ("work", "At work", "the box then always says whom you are talking to"), ("cloud", "In a data centre"),
        ("other", "Somewhere else")], now.str("place") or "home")
    out = {"language": language, "owner.name": name, "place": place, **choose_brain(ask, o, now)}
    strong = memory_gb() >= 7 and (os.cpu_count() or 1) >= 4
    voice = {"natural": "pocket", "small": "piper"}.get(o.voice) or ask.choice("Which voice?", [
        ("pocket", "Natural (Pocket TTS)", "wants a computer with four cores"), ("piper", "Small (Piper)", "also fast on a weak computer")],
        now.str("tts") or ("pocket" if strong else "piper"))
    out["tts"] = voice
    if o.port:
        out["port"] = o.port
    if voice == "pocket" and (now.str("language", "en") != language or not now.get("pocket.voice")):
        out["pocket.voice"] = POCKET_VOICES[language]
    out["piper.voice"] = f"models/piper/{PIPER[language]}.onnx"
    if now.get("stt"):
        out["stt"] = now.str("stt")
    else:   # Parakeet needs 3 GB while it runs
        out["stt"] = "parakeet" if memory_gb() >= 6 else "whisper"
    return out


# ------------------------------------------------------------------ setting up

def write_settings(answers: dict) -> None:
    config = ROOT / "config"
    config.mkdir(exist_ok=True)
    for file in (ROOT / "config.example").iterdir():
        if not (config / file.name).exists():
            shutil.copy(file, config / file.name)
    env = ROOT / ".env"
    if not any(read_env(env).get(k) for k in ("KISTE_TOKEN", "VOICE_TOKEN")):
        put_env(env, "KISTE_TOKEN", secrets.token_hex(24))
    env.chmod(0o600)
    text = (config / "kiste.toml").read_text(encoding="utf-8")
    for key, value in answers.items():
        if key.endswith(".key"):   # secrets never go into kiste.toml
            put_env(env, f"KISTE_{key.upper().replace('.', '_')}", value)
        else:
            text = put(text, key, value)
    write(config / "kiste.toml", text)


def settings_now() -> Settings:
    env = read_env(ROOT / ".env")
    token = {k: v for k, v in env.items() if k in ("KISTE_TOKEN", "VOICE_TOKEN")}   # an old one in the shell must not win, the server does not see it
    return Settings({**env, **os.environ, **token}, root=ROOT)


def who_listens(port: int) -> str:
    """The programs on this port as "name (number)", "" if that cannot be found out."""
    if WINDOWS:
        from .windows import who_listens
        return who_listens(port)
    lsof = shutil.which("lsof") or "/usr/sbin/lsof"
    try:
        out = subprocess.run([lsof, "-nP", f"-iTCP:{port}", "-sTCP:LISTEN", "-Fpc"], capture_output=True, text=True, timeout=20).stdout
    except (OSError, subprocess.TimeoutExpired):
        return ""
    return ", ".join(f"{name} ({pid})" for pid, name in re.findall(r"^p(\d+)\nc(.*)$", out, re.M))


def get_pocket() -> None:
    name = "pocket-tts.exe" if WINDOWS else "pocket-tts"
    target = ROOT / "bin" / name
    if target.exists():
        return
    machine = "aarch64" if platform.machine() in ("arm64", "aarch64") else "x86_64"
    system = {"darwin": "apple-darwin.tar.gz", "win32": "pc-windows-msvc.zip"}.get(sys.platform, "unknown-linux-gnu.tar.gz")
    file = POCKET_FILE.format(f"{machine}-{system}")
    with tempfile.TemporaryDirectory() as d:
        run("curl", "-fL", "--progress-bar", f"{POCKET}/{file}", "-o", f"{d}/{file}")
        run("curl", "-fLsS", f"{POCKET}/SHA256SUMS", "-o", f"{d}/sums")
        packed = Path(d, file).read_bytes()
        if f"{hashlib.sha256(packed).hexdigest()}  {file}" not in Path(d, "sums").read_text().replace(" *", "  "):
            raise Stop("The download of Pocket TTS is damaged, please try again")
        if file.endswith(".zip"):
            with zipfile.ZipFile(f"{d}/{file}") as z:
                content = z.read(next(n for n in z.namelist() if Path(n).name == name))
        else:
            with tarfile.open(f"{d}/{file}") as t:
                content = t.extractfile(next(m for m in t.getmembers() if m.isfile() and Path(m.name).name == name)).read()
    target.parent.mkdir(exist_ok=True)
    tmp = target.with_suffix(".tmp")
    tmp.write_bytes(content)
    tmp.chmod(0o755)
    tmp.replace(target)


def load_pocket(now: Settings) -> bool:
    """Its model comes with the first sentence, so let it speak one. Otherwise the small voice answers the first question, and without
    the autostart the download would end together with setup. If that fails nobody has to stop: the small voice is there."""
    cmd = service.programs(now)["pocket-tts"]
    if listening(now):
        return True
    voice = ["--voice", v] if (v := now.str("pocket.voice")) else []
    with tempfile.TemporaryDirectory() as d, busy("The natural voice, up to 1.5 GB"):
        done = subprocess.run([cmd[0], "generate", *cmd[cmd.index("--language"):], *voice, "--text", "Hello.", "--output-path", f"{d}/hello.wav"],
                              cwd=ROOT, env={**os.environ, **service.environment(now)}, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if done.returncode:
        why = done.stdout.decode(errors="replace").strip().splitlines()[-1:] or [f"error {done.returncode}"]
        show(f"The natural voice does not work yet, so the small one speaks: {why[0][:200]}\nTry again with:  kiste setup")
    return not done.returncode


def listening(now: Settings) -> bool:
    url = urlparse(now.str("pocket.url", "http://127.0.0.1:10042"))
    try:
        socket.create_connection((url.hostname, url.port or 80), 1).close()
        return True
    except OSError:
        return False


def get_piper(voice: str) -> None:
    """Always needed: it speaks when Pocket fails."""
    folder = ROOT / "models/piper"
    if (folder / f"{voice}.onnx").exists():
        return
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=folder) as d:   # into place only when complete, the download may be interrupted
        # With kiste loaded first, which finds the libraries that Windows does not have
        run(sys.executable, "-c", "import kiste, runpy; runpy.run_module('piper.download_voices', run_name='__main__', alter_sys=True)",
            "--download-dir", d, voice, cwd=ROOT)
        for end in (".onnx.json", ".onnx"):
            Path(d, voice + end).replace(folder / (voice + end))


def get_ears(name: str) -> None:
    # A process of its own, otherwise the model would be in memory twice when the server starts
    run(sys.executable, "-c", "import os, sys; from kiste import registry; from kiste.settings import Settings\n"
        "it = registry.load('stt', sys.argv[1], Settings(os.environ)).instance; hasattr(it, 'load') and it.load()", name, cwd=ROOT,
        env={**os.environ, "HF_HUB_DISABLE_SYMLINKS_WARNING": "1", "HF_HUB_VERBOSITY": "error"})   # advice for developers


def put_command() -> str:
    """The command `kiste`. Returns how to call it."""
    if WINDOWS:
        return put_windows_command()
    file = Path.home() / ".local/bin/kiste"
    if file.exists() and "python -m kiste" not in file.read_text(errors="ignore"):
        return f"cd {ROOT} && .venv/bin/python -m kiste"   # something else with this name
    file.parent.mkdir(parents=True, exist_ok=True)
    folder = str(ROOT).replace("'", "'\\''")
    write(file, f"#!/bin/sh\ncd '{folder}' && exec .venv/bin/python -m kiste \"$@\"\n", 0o755)
    return "kiste" if str(file.parent) in os.environ.get("PATH", "").split(":") and shutil.which("kiste") else str(file)


def put_windows_command() -> str:
    from .windows import add_to_path
    file = Path.home() / ".local/bin/kiste.cmd"
    if file.exists() and "python.exe -m kiste" not in file.read_text(encoding="oem", errors="ignore"):
        return f'cd "{ROOT}"; .venv\\Scripts\\python.exe -m kiste'
    file.parent.mkdir(parents=True, exist_ok=True)
    folder = str(ROOT).replace("%", "%%")
    text = f'@echo off\nsetlocal\nset PYTHONUTF8=1\ncd /d "{folder}" && .venv\\Scripts\\python.exe -m kiste %* & exit /b\n'   # in this line: uninstall deletes the file
    file.write_text(text, encoding="oem", newline="\r\n")   # that is how cmd reads it
    add_to_path(file.parent)
    return "kiste"   # counts in a new window, set_up says so


def options(args: list[str]):
    p = argparse.ArgumentParser(prog="kiste setup", description=__doc__)
    p.add_argument("--yes", action="store_true", help="no questions, take the suggestions")
    p.add_argument("--language", help="en or de")
    p.add_argument("--name", help="how it calls you")
    p.add_argument("--place", choices=("home", "work", "cloud", "other"), help="where this computer is; the box shows it")
    p.add_argument("--brain", help=f"who answers: {', '.join(registry.builtin('brain'))}, or one of your own from extensions/")
    p.add_argument("--folder", help="where the agent works")
    p.add_argument("--program", default="", help="the agent program, if it is in an unusual place")
    p.add_argument("--url", help="address of the language model, such as http://127.0.0.1:11434/v1")
    p.add_argument("--model", help="name of the language model at this address")
    p.add_argument("--voice", choices=("natural", "small"))
    p.add_argument("--port", type=int, help="for a second server on the same computer; 10041 is what everybody expects")
    p.add_argument("--awake", action="store_true", help="Mac and Windows: do not sleep while on mains power (closing the lid still does it)")
    p.add_argument("--no-autostart", action="store_true", help="only set it up, start it yourself with kiste serve")
    p.add_argument("--no-test", action="store_true", help="no question at the end")
    p.add_argument("--no-box", action="store_true", help="do not ask about the box, the iPhone and the app")
    p.add_argument("--app", action="store_true", help="Mac: install the app as well")
    return p.parse_args(args)


def set_up(ask: Ask, o) -> None:
    if shutil.disk_usage(ROOT).free < 6 * GB:
        raise Stop("Please make room first: this needs 6 GB")
    now = settings_now()
    speak(now.str("language") or system_language())
    answers = questions(ask, o, now)
    background = not o.no_autostart and service.autostart().available() and ask.on("Start it together with the computer?")
    awake = o.awake or (sys.platform in ("darwin", "win32") and background and ask.on(
        "Keep the computer awake while it is plugged in? Asleep, it answers nobody" if WINDOWS else
        "Keep the Mac awake while it is plugged in? Asleep, it answers nobody", False))
    box = not (o.no_box or ask.yes) and ask.on("Do you already have a Kiste, the box, and want to set it up now with a USB cable?")
    from . import app, phone, usb   # they need this file
    iphone = not (o.no_box or ask.yes) and phone.possible(now.data) and ask.on("Do you want to ask with an iPhone as well, without the box?")
    from_app = "KISTE_FROM_APP" in os.environ   # it has opened this terminal: client/desktop/src/terminal.rs
    window = o.app or (sys.platform in ("darwin", "win32") and answers["place"] != "cloud" and not (o.no_box or ask.yes or from_app) and ask.on(
        "Do you want the app for this Mac as well, to talk and to dictate into any program?" if sys.platform == "darwin" else
        "Do you want the app for this computer as well, to talk and to dictate into any program?"))
    reachable(ask, o.port or now.int("port", 10041))
    print(f"\n{paint(tr('That was all.'), 'bold')} {tr('Now it loads up to 4 GB the first time, which takes a while.')}")

    if WINDOWS:
        from . import windows
        windows.write_certificates(ROOT / "data/certificates.pem")
        os.environ |= service.certificates()
    write_settings(answers)   # first of all: whatever goes wrong from here on, nobody has to answer again
    if (setup := registry.setup_of(answers["brain"], now)) and (more := setup.prepare(ask, settings_now())):
        write_settings(more)
    now = settings_now()
    say("Voice")
    if now.str("tts") == "pocket":
        get_pocket()
    natural = now.str("tts") == "pocket" and load_pocket(now)
    get_piper(PIPER[answers["language"]])
    say("Speech recognition")
    get_ears(now.str("stt"))

    client, temporary = Client(now), []
    if not background and not o.no_autostart and service.autostart().installed():   # "no" to the autostart, and there is one from before
        service.autostart().uninstall()
    env = service.environment(now)
    say("Starting")
    if background:
        service.autostart().install(service.programs(now), env, awake)
    elif not client.healthy():
        temporary = [subprocess.Popen(cmd, cwd=ROOT, env={**os.environ, **env}, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                     for cmd in service.programs(now).values()]
    try:
        with busy("Waiting for the server"):
            healthy = client.wait_healthy(120)
            until = time.monotonic() + 60
            while healthy and natural and not listening(now) and time.monotonic() < until:   # it takes longer than the server
                time.sleep(0.5)
        if not healthy:
            raise Stop("The server does not answer. What is wrong: kiste doctor")
        if not client.accepted():
            port = now.int("port", 10041)
            raise Stop(f"Another Kiste server with another token is running on port {port}: {who_listens(port) or 'unknown program'}.\n"
                       f"Stop it ({'taskkill /F /PID' if WINDOWS else 'kill'} and the number in brackets), then run "
                       f"{'kiste setup' if WINDOWS else './install.sh'} again. Your answers are saved")
        if not o.no_test:
            question = {"de": "Was ist die Hauptstadt von Frankreich?"}.get(answers["language"], "What is the capital of France?")
            say("Trying it out")
            with busy(question):
                job = client.ask(question, 300)
            if job.get("answer"):
                with talking(question, job["answer"]):
                    client.play(job)
            else:
                show(f"That did not work: {job.get('error') or 'no answer'}\nWhat is wrong: kiste doctor")
    finally:
        for p in temporary:
            p.terminate()
            p.wait()
    first = not (Path.home() / ".local/bin/kiste.cmd").exists()
    command = put_command()
    print(f"\n  {mark(True)} {paint(tr('Done'), 'bold')}, {tr(f'this is Kiste {version.here(ROOT)}')}\n")
    for what, how in [("Ask here", f'{command} ask "{tr("What time is it?")}"'), ("Something is wrong", f"{command} doctor"),
                      *([] if background else [("Start it", f"{command} serve")]),
                      ("Box, app or iPhone", f"{command} connect")]:
        print(f"  {tr(what):<23}{paint(how, 'orange')}")
    if sys.platform == "darwin":
        print("\n  " + tr("If macOS asks whether Python may accept incoming connections: allow it, otherwise no other device reaches the server."))
    if WINDOWS and first:   # asking for the command does not help: install.ps1 knows it, the window it was started from does not
        print("\n  " + tr("If a window does not know the command kiste yet, open a new one."))
    if WINDOWS and background:
        print("\n  " + tr("The server runs while you are logged in, and not while the computer sleeps."))
    os.environ |= read_env(ROOT / ".env")
    if from_app:
        app.connect(Settings(os.environ))
        print(f"\n  {mark(True)} {tr('The app is connected now. You can close this window.')}")
    if window:
        say("App")
        app.main([])   # if that does not work the server runs all the same
    if box:
        usb.main([])
    if iphone:
        phone.main([])


def main(args: list[str]) -> int:
    o = options(args)
    try:
        set_up(Ask(o.yes), o)
        return 0
    except Stop as e:
        wrong(e)
    except OSError as e:
        wrong(f"{e}\nRun kiste setup again, it goes on where it stopped")
    except EOFError:
        wrong("Nobody answers. Without questions: --yes")
    except subprocess.CalledProcessError as e:
        wrong(f"{Path(e.cmd[0]).name} failed. Run kiste setup again, it goes on where it stopped")
    return 1
