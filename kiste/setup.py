"""kiste setup: asks everything it has to know, then sets up the server. Run it again to change an answer, what you have
stays. Without questions: --yes takes the suggestions, options say otherwise.
"""
from __future__ import annotations

import argparse
import difflib
import hashlib
import http.client
import json
import os
import re
import secrets
import shlex
import shutil
import socket
import subprocess
import sys
import tarfile
import tempfile
import urllib.error
import urllib.request
from pathlib import Path

from . import registry, service
from .client import Client
from .settings import ROOT, Settings, read_env
from .terminal import Ask, Stop, busy, mark, paint, say, talking

PIPER = {"de": "de_DE-thorsten-medium", "en": "en_US-lessac-medium"}
POCKET_VOICES = {"de": "azelma", "en": ""}
POCKET = "https://github.com/kyutai-labs/pocket-tts/releases/download/v4.0.1"
POCKET_FILE = "pocket-tts-3.3.0-{}.tar.gz"
LOCAL = {"Ollama": "http://127.0.0.1:11434/v1", "LM Studio": "http://127.0.0.1:1234/v1"}
PROTECTED = ("Documents", "Desktop", "Downloads", "Library/Mobile Documents")   # by macOS, the last one is iCloud
GB = 1 << 30


def run(*cmd: str, **more) -> None:
    subprocess.run(cmd, check=True, **more)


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

def program(name: str) -> str:
    places = (Path.home() / ".local/bin", Path("/opt/homebrew/bin"), Path("/usr/local/bin"))
    return shutil.which(name) or next((str(p / name) for p in places if os.access(p / name, os.X_OK)), "")


def logged_in(name: str, path: str) -> bool:
    cmd = {"claude": ["auth", "status"], "codex": ["login", "status"]}[name]
    try:
        r = subprocess.run([path, *cmd], capture_output=True, text=True, timeout=30, stdin=subprocess.DEVNULL)
    except (OSError, subprocess.TimeoutExpired):
        return False
    return r.returncode == 0 and '"loggedIn": false' not in r.stdout


def models_at(url: str, key: str = "", timeout: float = 3) -> tuple[int, list[str]]:
    """Asks an OpenAI-compatible address for its models. Returns the code of the answer, 0 = nobody there, and the models."""
    try:
        head = {"Authorization": f"Bearer {key}"} if key else {}
        with urllib.request.urlopen(urllib.request.Request(f"{url}/models", headers=head), timeout=timeout) as r:
            return r.status, [m["id"] for m in json.load(r)["data"] if "embed" not in m["id"]]
    except urllib.error.HTTPError as e:
        return e.code, []
    except (OSError, http.client.HTTPException, UnicodeError):
        return 0, []
    except (ValueError, KeyError, TypeError):   # a web page, for example
        return 404, []


def memory_gb() -> float:
    return os.sysconf("SC_PAGE_SIZE") * os.sysconf("SC_PHYS_PAGES") / GB


def address(port: int) -> str:
    """How the box reaches this computer. A name survives a new IP address, but only works if somebody answers for it."""
    host = ""
    if sys.platform == "darwin":
        host = subprocess.run(["scutil", "--get", "LocalHostName"], capture_output=True, text=True).stdout.strip()
    elif Path("/run/avahi-daemon/socket").exists():
        host = socket.gethostname().partition(".")[0]
    if host:
        return f"http://{host}.local:{port}"
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        try:
            s.connect(("192.0.2.1", 9))   # sends nothing, only asks which way it would go
            return f"http://{s.getsockname()[0]}:{port}"
        except OSError:
            return f"http://<address of this computer>:{port}"


# ------------------------------------------------------------------ questions

def about_folder(typed: str) -> tuple[str, str]:
    """The folder that is meant, and what speaks against it. Creates nothing yet."""
    try:
        if len(parts := shlex.split(typed)) == 1:   # dragged from the Finder into the terminal: My\ Notes
            typed = parts[0]
    except ValueError:   # a single ' is part of the name
        pass
    try:
        folder = Path.home() / Path(typed).expanduser()
        missing = [p for p in (folder, *folder.parents) if not p.exists()]
        there = missing[-1].parent if missing else folder
        if not there.is_dir():
            raise Stop(f"{there} is a file, not a folder")
        if not os.access(there, os.R_OK | os.W_OK | os.X_OK):
            raise Stop(f"There is no {missing[-1]}, and you may not create it" if missing else f"You may not write in {folder}")
    except (OSError, RuntimeError) as e:   # nobody may look there, or ~somebody who does not exist
        raise Stop(f"{typed}: {getattr(e, 'strerror', None) or e}") from None
    if sys.platform == "darwin" and any(folder.is_relative_to(Path.home() / x) for x in PROTECTED):
        return str(folder), f"macOS protects {folder}: a program in the background may only read it with Full Disk Access, " \
                            "which is under Privacy & Security in the System Settings."
    if folder == Path.home():
        return str(folder), "That is everything you have. It could read and change all of it."
    return str(folder), f"There is no {missing[-1]} yet, it would be new." if len(missing) > 1 else ""


def choose_folder(ask: Ask, o, before: str) -> str:
    while True:
        folder = ask.text("In which folder does it work? A folder of its own is safest, a new one is fine",
                          before or str(Path.home() / "notes"), about_folder, o.folder, folder=True)
        try:
            Path(folder).mkdir(parents=True, exist_ok=True)
            return folder
        except OSError as e:
            if ask.yes or o.folder:
                raise Stop(f"{folder}: {e.strerror}") from None
            print(f"{folder}: {e.strerror}")


def about_address(typed: str) -> tuple[str, str]:
    url = typed.rstrip("/").removesuffix("/chat/completions")
    if not re.match(r"https?://[^/\s]", url):
        raise Stop("It has to begin with http:// or https://")
    code, _ = models_at(url, timeout=10)
    if code == 404 and not url.endswith("/v1") and models_at(f"{url}/v1", timeout=10)[0] not in (0, 404):
        return f"{url}/v1", ""
    return url, {0: f"Nobody answers at {url}.", 404: f"Something answers at {url}, but it does not know any models."}.get(code, "")


def choose_brain(ask: Ask, o, now: Settings) -> dict:
    """Who answers: looks what is there, and returns the settings for it."""
    known = [*registry.available("brain", now), *LOCAL]
    if o.brain and o.brain not in known:
        raise Stop(f"--brain {o.brain} does not exist, only: {', '.join(known)}")
    if o.program and not shutil.which(o.program):
        raise Stop(f"--program {o.program} is not a program")
    if o.folder:
        about_folder(o.folder)
    with busy("Looking who is there to answer"):
        found = {"claude-code": program("claude"), "codex": program("codex")}
        local = {name: models for name, url in LOCAL.items() if (models := models_at(url)[1])}
        options = []
        for brain, title, cli in (("claude-code", "Claude Code", "claude"), ("codex", "Codex", "codex")):
            if found[brain]:
                options.append((brain, title, "ready" if logged_in(cli, found[brain]) else "found, you still have to log in"))
    if not found["claude-code"]:
        options.append(("claude-code", "Claude Code", "gets installed now, needs an account with Anthropic"))
    only = "only talks, no files and no tools"
    options += [(name, f"{name} on this computer", f"{', '.join(models[:3])}, {only}") for name, models in local.items()]
    options.append(("openai-compatible", "OpenAI, OpenRouter, Mistral or another address", only))
    if (mine := now.str("brain")) and mine not in [x[0] for x in options]:
        options.append((mine, mine, "as it is now"))
    if ask.yes and not (o.brain or now.get("brain") or any(found.values()) or local):
        raise Stop("No language model found. Install Claude Code (https://code.claude.com), or say which one: "
                   "--brain openai-compatible --url http://127.0.0.1:11434/v1 --model ...")
    ready = [b for b in found if found[b]] + list(local)   # suggest what is there before something has to be installed
    brain = o.brain or ask.choice("Who answers?", options, now.str("brain") or [*ready, "claude-code"][0])

    if brain in ("claude-code", "codex"):
        table, cli = brain.replace("-", "_"), brain.partition("-")[0]
        path = os.path.abspath(shutil.which(o.program)) if o.program else found[brain]
        if not path and brain == "codex":
            raise Stop("Codex is missing: https://developers.openai.com/codex/cli")
        out = {"brain": brain, f"{table}.folder": choose_folder(ask, o, now.str(f"{table}.folder")), f"{table}.program": path}
        if brain == "codex":
            may = ask.on("May it change files in this folder? Without that it only reads", now.str("codex.sandbox") != "read-only")
            out["codex.sandbox"] = "workspace-write" if may else "read-only"
        return out

    if brain not in LOCAL and brain != "openai-compatible":   # one of your own, from extensions/
        return {"brain": brain}
    before = now.str("openai_compatible.url")
    url = LOCAL.get(brain) or ask.text("Address of the interface", before or "https://api.openai.com/v1", about_address, o.url)
    out, models = {"brain": "openai-compatible", "openai_compatible.url": url}, local.get(brain, [])

    def about_key(key: str) -> tuple[str, str]:
        code, models[:] = models_at(url, key, 10)
        if code in (401, 403) and not key:
            raise Stop("It wants a key" + (", in the environment: KISTE_OPENAI_COMPATIBLE_KEY=..." if ask.yes else ""))
        return key, "The address does not accept this key." if code in (401, 403) else ""

    def about_model(name: str) -> tuple[str, str]:
        if not name:
            raise Stop("A model is needed" + (": --model ..." if ask.yes else ""))
        if not models or name in models or f"{name}:latest" in models:
            return name, ""
        near = difflib.get_close_matches(name, models, 3, 0.5)
        return name, f"The address does not know {name}{', but ' + ', '.join(near) if near else ''}."

    if brain not in LOCAL:   # a key never goes to another address than the one it was typed in for
        key = now.str("openai_compatible.key") if ask.yes or before in ("", url) else ""
        key = key or (os.environ.get("OPENAI_API_KEY", "") if "://api.openai.com/" in url else "")
        if not key or about_key(key)[1]:
            key = key if key and ask.yes else ask.secret("Key (stays in .env, is not shown)", about_key)
        if key:
            out["openai_compatible.key"] = key
    model = now.str("openai_compatible.model")
    if not (o.model or model) and len(models) == 1:
        model = models[0]
    elif not o.model and 1 < len(models) <= 12:
        model = ask.choice("Which model?", [(m, m) for m in models], model or models[0])
    else:
        model = ask.text("Which model?", model, about_model, o.model)
    return {**out, "openai_compatible.model": model}


def questions(ask: Ask, o, now: Settings) -> dict:
    """All answers as settings. Everything is asked here at the beginning, after that nobody has to wait."""
    german = os.environ.get("LANG", "").startswith("de")
    language = o.language or ask.choice("Which language do you speak with it?", [("en", "English"), ("de", "Deutsch")],
                                        now.str("language") or ("de" if german else "en"))
    if language not in PIPER:
        raise Stop("--language en or de. How to add another one: docs/extend.md")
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
    lsof = shutil.which("lsof") or "/usr/sbin/lsof"
    try:
        out = subprocess.run([lsof, "-nP", f"-iTCP:{port}", "-sTCP:LISTEN", "-Fpc"], capture_output=True, text=True, timeout=20).stdout
    except (OSError, subprocess.TimeoutExpired):
        return ""
    return ", ".join(f"{name} ({pid})" for pid, name in re.findall(r"^p(\d+)\nc(.*)$", out, re.M))


def agent_ready(ask: Ask, brain: str, path: str) -> str:
    """Install and log in the agent program if needed, returns where it is."""
    cli = brain.partition("-")[0]
    if not path:
        say("Claude Code")
        run("curl", "-fsSL", "https://claude.ai/install.sh", "-o", str(ROOT / "data/claude-install.sh"))
        run("bash", str(ROOT / "data/claude-install.sh"))
        path = program(cli)
        if not path:
            raise Stop("Claude Code is installed, but not in ~/.local/bin. Open a new terminal and run kiste setup again")
    if not logged_in(cli, path):
        if ask.yes:
            print(f"Not logged in yet. Do that before the first question: {cli} {'auth ' if cli == 'claude' else ''}login")
        else:
            say(f"Log in to {brain}")
            subprocess.run([path, *(["auth", "login"] if cli == "claude" else ["login"])])
    return path


def get_pocket() -> None:
    target = ROOT / "bin/pocket-tts"
    if target.exists():
        return
    machine = "aarch64" if os.uname().machine in ("arm64", "aarch64") else "x86_64"
    file = POCKET_FILE.format(f"{machine}-{'apple-darwin' if sys.platform == 'darwin' else 'unknown-linux-gnu'}")
    with tempfile.TemporaryDirectory() as d:
        run("curl", "-fL", "--progress-bar", f"{POCKET}/{file}", "-o", f"{d}/{file}")
        run("curl", "-fLsS", f"{POCKET}/SHA256SUMS", "-o", f"{d}/sums")
        packed = Path(d, file).read_bytes()
        if f"{hashlib.sha256(packed).hexdigest()}  {file}" not in Path(d, "sums").read_text().replace(" *", "  "):
            raise Stop("The download of Pocket TTS is damaged, please try again")
        with tarfile.open(f"{d}/{file}") as t:
            member = next(m for m in t.getmembers() if m.isfile() and Path(m.name).name == "pocket-tts")
            content = t.extractfile(member).read()
    target.parent.mkdir(exist_ok=True)
    tmp = target.with_suffix(".tmp")
    tmp.write_bytes(content)
    tmp.chmod(0o755)
    tmp.replace(target)


def get_piper(voice: str) -> None:
    """Always needed: it speaks when Pocket fails."""
    folder = ROOT / "models/piper"
    if (folder / f"{voice}.onnx").exists():
        return
    folder.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=folder) as d:   # into place only when complete, the download may be interrupted
        run(sys.executable, "-m", "piper.download_voices", "--download-dir", d, voice)
        for end in (".onnx.json", ".onnx"):
            Path(d, voice + end).replace(folder / (voice + end))


def get_ears(name: str) -> None:
    # A process of its own, otherwise the model would be in memory twice when the server starts
    run(sys.executable, "-c", "import os, sys; from kiste import registry; from kiste.settings import Settings\n"
        "it = registry.load('stt', sys.argv[1], Settings(os.environ)).instance; hasattr(it, 'load') and it.load()", name, cwd=ROOT)


def put_command() -> str:
    """The command `kiste`. Returns how to call it."""
    file = Path.home() / ".local/bin/kiste"
    if file.exists() and "python -m kiste" not in file.read_text(errors="ignore"):
        return f"cd {ROOT} && .venv/bin/python -m kiste"   # something else with this name
    file.parent.mkdir(parents=True, exist_ok=True)
    folder = str(ROOT).replace("'", "'\\''")
    write(file, f"#!/bin/sh\ncd '{folder}' && exec .venv/bin/python -m kiste \"$@\"\n", 0o755)
    return "kiste" if str(file.parent) in os.environ.get("PATH", "").split(":") and shutil.which("kiste") else str(file)


def options(args: list[str]):
    p = argparse.ArgumentParser(prog="kiste setup", description=__doc__)
    p.add_argument("--yes", action="store_true", help="no questions, take the suggestions")
    p.add_argument("--language", help="en or de")
    p.add_argument("--name", help="how it calls you")
    p.add_argument("--place", choices=("home", "work", "cloud", "other"), help="where this computer is; the box shows it")
    p.add_argument("--brain", help="who answers: claude-code, codex, openai-compatible, or one of your own from extensions/")
    p.add_argument("--folder", help="where the agent works")
    p.add_argument("--program", default="", help="the agent program, if it is in an unusual place")
    p.add_argument("--url", help="address for openai-compatible, such as http://127.0.0.1:11434/v1")
    p.add_argument("--model", help="model for openai-compatible")
    p.add_argument("--voice", choices=("natural", "small"))
    p.add_argument("--port", type=int, help="for a second server on the same computer; 10041 is what everybody expects")
    p.add_argument("--awake", action="store_true", help="Mac: do not sleep while on mains power (closing the lid still does it)")
    p.add_argument("--no-autostart", action="store_true", help="only set it up, start it yourself with kiste serve")
    p.add_argument("--no-test", action="store_true", help="no question at the end")
    p.add_argument("--no-box", action="store_true", help="do not ask about the box and the iPhone")
    return p.parse_args(args)


def set_up(ask: Ask, o) -> None:
    if shutil.disk_usage(ROOT).free < 6 * GB:
        raise Stop("Please make room first: this needs 6 GB")
    now = settings_now()
    answers = questions(ask, o, now)
    background = not o.no_autostart and service.autostart().available() and ask.on("Start it together with the computer?")
    awake = o.awake or (sys.platform == "darwin" and background and ask.on(
        "Keep the Mac awake while it is plugged in? Asleep, it cannot answer the box", False))
    box = not (o.no_box or ask.yes) and ask.on("Do you already have a Kiste, the box, and want to set it up now with a USB cable?")
    from . import phone, usb   # both need this file
    iphone = not (o.no_box or ask.yes) and phone.possible(now.data) and ask.on("Do you want to ask with an iPhone as well, without the box?")
    print(f"\n{paint('That was all.', 'bold')} Now it loads up to 4 GB the first time, which takes a while.")

    write_settings(answers)   # first of all: whatever goes wrong from here on, nobody has to answer again
    key = f"{answers['brain'].replace('-', '_')}.program"
    if key in answers and (path := agent_ready(ask, answers["brain"], answers[key])) != answers[key]:
        write_settings({key: path})
    now = settings_now()
    say("Voice")
    if now.str("tts") == "pocket":
        get_pocket()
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
        if not healthy:
            raise Stop("The server does not answer. What is wrong: kiste doctor")
        if not client.accepted():
            port = now.int("port", 10041)
            raise Stop(f"Another Kiste server with another token is running on port {port}: {who_listens(port) or 'unknown program'}.\n"
                       "Stop it (kill and the number in brackets), then run ./install.sh again. Your answers are saved")
        if not o.no_test:
            question = {"de": "Was ist die Hauptstadt von Frankreich?"}.get(answers["language"], "What is the capital of France?")
            say("Trying it out")
            with busy(question):
                job = client.ask(question, 300)
            if job.get("answer"):
                with talking(question, job["answer"]):
                    client.play(job)
            else:
                print(f"That did not work: {job.get('error') or 'no answer'}\nWhat is wrong: kiste doctor")
    finally:
        for p in temporary:
            p.terminate()
            p.wait()
    command = put_command()
    print(f"\n  {mark(True)} {paint('Done', 'bold')}\n")
    for what, how in [("Ask here", f'{command} ask "What time is it?"'), ("Something is wrong", f"{command} doctor"),
                      *([] if background else [("Start it", f"{command} serve")]),
                      ("Set up a box over USB", f"{command} box"), ("Ask with the iPhone", f"{command} phone")]:
        print(f"  {what:<23}{paint(how, 'orange')}")
    print(f"\n  Without a cable the box needs this (Settings, Setup):\n  {'Address':<23}{address(now.int('port', 10041))}\n"
          f"  {'Token':<23}{now.str('token')}")
    if sys.platform == "darwin":
        print("\n  If macOS asks whether Python may accept incoming connections: allow it, otherwise the box cannot reach the server.")
    os.environ |= read_env(ROOT / ".env")
    if box:
        usb.main([])
    if iphone:
        phone.main([])


def main(args: list[str]) -> int:
    o = options(args)
    try:
        set_up(Ask(o.yes), o)
    except Stop as e:
        print(f"\n{paint('ERROR:', 'red')} {e}", file=sys.stderr)
        return 1
    except OSError as e:
        print(f"\n{paint('ERROR:', 'red')} {e}\nRun kiste setup again, it goes on where it stopped", file=sys.stderr)
        return 1
    except EOFError:
        print("\nNobody answers. Without questions: --yes", file=sys.stderr)
        return 1
    except subprocess.CalledProcessError as e:
        print(f"\nERROR: {Path(e.cmd[0]).name} failed. Run kiste setup again, it goes on where it stopped", file=sys.stderr)
        return 1
    return 0
