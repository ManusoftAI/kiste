"""install.sh and the command `kiste`: kiste/setup.py, service.py, doctor.py, update.py."""
import argparse
import http.server
import os
import plistlib
import re
import shutil
import subprocess
import threading
import time
import tomllib

import pytest

from conftest import ROOT
from kiste import __main__ as command, agent_setup
from kiste.adapters.brain import _openai_setup
from kiste import app, doctor, phone, serve, service, setup, update, usb, version
from kiste.settings import Settings, read_env


# ------------------------------------------------------------------ install.sh

@pytest.fixture
def fresh(tmp_path):
    """A computer with nothing on it: programs that only write down that they were called."""
    home, stubs, log = tmp_path / "home", tmp_path / "stubs", tmp_path / "log"
    home.mkdir()
    stubs.mkdir()
    # git "clones" a tree whose python writes down how the setup was started
    python = f'#!/bin/sh\necho "python $@" >> {log}\n'
    for name, text in {"uname": 'case "$1" in -s) echo "${SYSTEM:-Linux}";; *) echo "${MACHINE:-x86_64}";; esac', "sw_vers": "echo 15.1",
                       "security": "echo BEGIN CERTIFICATE", "xcode-select": "exit 0", "uv": f'echo "uv $@" >> {log}', "id": "echo 1000",
                       "git": f'echo "git $@" >> {log}; for d; do :; done; mkdir -p "$d/kiste" "$d/.venv/bin"; touch "$d/kiste/server.py"\n'
                              f"cat > \"$d/.venv/bin/python\" <<'X'\n{python}X\nchmod +x \"$d/.venv/bin/python\""}.items():
        (stubs / name).write_text(f"#!/bin/sh\n{text}\n")
        (stubs / name).chmod(0o755)
    env = {"HOME": str(home), "PATH": f"{stubs}:/usr/bin:/bin"}

    def start(script, *args, **more):
        r = subprocess.run(["bash", "-s", "--", *args], input=script, env={**env, **more}, capture_output=True, text=True,
                           start_new_session=True, cwd=tmp_path)   # no terminal, as for an agent
        return r, log.read_text().splitlines() if log.exists() else []
    start.home = home
    return start


SCRIPT = (ROOT / "install.sh").read_text()


@pytest.mark.parametrize("system,machine", [("Linux", "x86_64"), ("Linux", "aarch64"), ("Darwin", "arm64")])
def test_installer_through_a_pipe(fresh, system, machine):
    r, calls = fresh(SCRIPT, "--name", "Anna", SYSTEM=system, MACHINE=machine)
    assert r.returncode == 0, r.stderr
    assert [c.split()[0] for c in calls] == ["git", "uv", "python"] and calls[2] == "python -m kiste setup --yes --name Anna"
    assert (fresh.home / "kiste/data/certificates.pem").exists() == (system == "Darwin")


def test_a_broken_download_does_nothing(fresh):
    """bash runs what it gets line by line."""
    for n in range(0, SCRIPT.rindex('main "$@"'), 97):
        assert fresh(SCRIPT[:n])[1] == [], n


@pytest.mark.parametrize("env,says", [({"SYSTEM": "Darwin", "MACHINE": "x86_64"}, "Apple chip"), ({"SYSTEM": "MINGW64"}, "and on Linux"),
                                      ({"SYSTEM": "Darwin", "MACHINE": "arm64", "KISTE_HOME": "{home}/Documents/kiste"}, "Move it")])
def test_installer_says_why_not(fresh, env, says):
    r, calls = fresh(SCRIPT, **{k: v.format(home=fresh.home) for k, v in env.items()})
    assert r.returncode == 1 and says in r.stderr and not calls


def test_installer_leaves_other_folders_alone(fresh):
    (fresh.home / "kiste").mkdir()
    (fresh.home / "kiste/diary.txt").write_text("mine")
    r, calls = fresh(SCRIPT)
    assert r.returncode == 1 and "something else" in r.stderr and not calls


def test_package_has_what_the_readme_links_to():
    """install/pack.sh once left out half of the guides."""
    packed = re.search(r"FILES=\(([^)]*)\)", (ROOT / "install/pack.sh").read_text())[1].split()
    for link in re.findall(r"\]\((?!http|#)([^)#]+)", (ROOT / "README.md").read_text()):
        assert any(link == p or link.startswith(p + "/") for p in packed), link
    assert all((ROOT / p).exists() for p in packed)


# ------------------------------------------------------------------ kiste setup

@pytest.fixture
def place(tmp_path, monkeypatch):
    """An installation in a folder of its own. Nothing is loaded, nothing is started."""
    root = tmp_path / "it's mine"
    (root / "config.example").mkdir(parents=True)
    for f in (ROOT / "config.example").iterdir():
        (root / "config.example" / f.name).write_bytes(f.read_bytes())
    monkeypatch.setenv("HOME", str(tmp_path))
    if os.name == "nt":   # the questions as on Linux, what is different there: test_windows.py
        from kiste import windows
        monkeypatch.setenv("USERPROFILE", str(tmp_path))
        monkeypatch.setattr(setup.sys, "platform", "linux")
        monkeypatch.setattr(windows, "firewall_open", lambda _: True)
        monkeypatch.setattr(windows, "add_to_path", lambda _: True)
        monkeypatch.setattr(windows, "write_certificates", lambda _: None)
    for name in [k for k in os.environ if k.startswith(("KISTE_", "VOICE_", "OPENAI"))]:
        monkeypatch.delenv(name)
    for module in (setup, agent_setup, serve, service, doctor, update):
        monkeypatch.setattr(module, "ROOT", root)
    here = argparse.Namespace(root=root, found=["claude"], models={}, memory=16, loaded=[], home=tmp_path)
    monkeypatch.setattr(agent_setup, "program", lambda name: f"/bin/{name}" if name in here.found else "")
    monkeypatch.setattr(agent_setup.AgentProgram, "logged_in", lambda *_: True)
    monkeypatch.setattr(_openai_setup, "models_at", lambda url, *_, **__: (200, here.models[url]) if url in here.models else (0, []))
    for module in (setup, agent_setup):
        monkeypatch.setattr(module, "run", lambda *cmd, **_: pytest.fail(f"a test must not run {cmd}"))
    monkeypatch.setattr(setup, "memory_gb", lambda: here.memory)
    for name in ("get_pocket", "load_pocket", "get_piper", "get_ears"):
        monkeypatch.setattr(setup, name, lambda *a, name=name: here.loaded.append((name, *a)))
    monkeypatch.setattr(setup.Client, "wait_healthy", lambda *_: True)
    monkeypatch.setattr(setup.Client, "healthy", lambda *_: True)
    monkeypatch.setattr(setup.Client, "accepted", lambda *_: True)
    monkeypatch.setattr(phone, "possible", lambda _: False)   # otherwise one more question
    here.read = lambda: tomllib.loads((root / "config/kiste.toml").read_text())
    return here


def answer(monkeypatch, *answers):
    it = iter(answers)
    monkeypatch.setattr("builtins.input", lambda _prompt: next(it))
    monkeypatch.setattr("getpass.getpass", lambda _prompt: next(it))
    return it


QUIET = ["--no-autostart", "--no-test"]


def test_setup_without_questions(place, capsys):
    assert setup.main(["--yes", "--name", 'An"na', "--language", "de", *QUIET]) == 0
    c, env = place.read(), read_env(place.root / ".env")
    assert (c["brain"], c["language"], c["owner"]["name"]) == ("claude-code", "de", 'An"na')
    assert c["claude_code"]["folder"] == str(place.home / "notes") and (place.home / "notes").is_dir()
    shown = capsys.readouterr().out   # the token only comes with `kiste connect`: what an installer writes gets copied and shown around
    assert len(env["KISTE_TOKEN"]) == 48 and env["KISTE_TOKEN"] not in shown and "connect" in shown
    if os.name == "nt":   # no such rights there, and the command: test_windows.py
        return
    assert (place.root / ".env").stat().st_mode & 0o777 == 0o600
    shown = subprocess.run(["sh", str(place.home / ".local/bin/kiste")], capture_output=True, text=True).stderr
    assert ".venv/bin/python" in shown and "cd" not in shown   # it found the folder, there just is no python in it


def test_natural_voice_is_loaded_before_the_first_answer(tmp_path, monkeypatch, capsys):
    """The model came while the first question was answered, by the small voice, and without the autostart setup then threw it away."""
    (tmp_path / "config").mkdir()
    (tmp_path / "config/kiste.toml").write_text('tts = "pocket"\nlanguage = "de"\n[pocket]\nvoice = "azelma"\nurl = "http://127.0.0.1:9"\n')
    now = Settings({}, tmp_path)
    ran = []
    for code, said in ((0, b""), (1, b"INFO: loading\nno network\n")):
        monkeypatch.setattr(setup.subprocess, "run", lambda cmd, code=code, said=said, **_: ran.append(cmd) or subprocess.CompletedProcess(cmd, code, said))
        assert setup.load_pocket(now) is (code == 0)
    assert ran[0][1:4] == ["generate", "--language", "german_24l"] and ran[0][ran[0].index("--voice") + 1] == "azelma"
    assert "no network" in capsys.readouterr().out


def test_second_run_keeps_everything(place, monkeypatch):
    setup.main(["--yes", "--name", "Anna", *QUIET])
    file = place.root / "config/kiste.toml"
    file.write_text(file.read_text().replace("# effort = ", "effort = ") + "\n[mine]\nx = 1\n")
    before, env = file.read_text(), (place.root / ".env").read_text()
    rest = answer(monkeypatch, "", "", "", "", "", "", "n")   # Enter = as it was; no box
    assert setup.main(QUIET) == 0 and next(rest, None) is None
    assert file.read_text() == before and (place.root / ".env").read_text() == env


def test_the_first_time_on_windows_it_says_where_the_command_works(place, monkeypatch, capsys):
    """The window it was started from does not know it yet, even if the installer does."""
    from kiste import windows
    file = place.home / ".local/bin/kiste.cmd"

    def put():
        file.parent.mkdir(parents=True, exist_ok=True)
        file.write_text("")
        return "kiste"
    monkeypatch.setattr(setup, "WINDOWS", True)
    monkeypatch.setattr(setup, "put_command", put)
    monkeypatch.setattr(windows, "firewall_open", lambda _: True)
    monkeypatch.setattr(windows, "write_certificates", lambda _: None)
    said = []
    for _ in range(2):
        assert setup.main(["--yes", *QUIET]) == 0
        said.append("open a new one" in capsys.readouterr().out)
    assert said == [True, False]


def test_codex_may_only_write_after_a_yes(place, monkeypatch):
    place.found = ["codex"]
    for reply, sandbox in (("n", "read-only"), ("y", "workspace-write")):
        answer(monkeypatch, "1", "", "2", "1", str(place.home / "work"), reply, "2", "n")
        assert setup.main(QUIET) == 0
        assert place.read()["place"] == "work"
        assert (place.read()["brain"], place.read()["codex"]["sandbox"], place.read()["tts"]) == ("codex", sandbox, "piper")


NEW_AGENT = '''
from kiste.agent_setup import AgentProgram, Switch
from kiste.contracts import Capabilities, Done, Say

SETUP = AgentProgram("my-agent", "My Agent", "myagent", "https://example.com", login="signin", status="whoami", denies="nobody",
                     resume_with="continue {session}", switches=(Switch("careful", "Careful?", yes="very", no="not"),))


class MyAgent:
    capabilities = Capabilities(sessions=True, tools=True)

    def ask(self, turn):
        yield Say("Yes.")
        yield Done("s1")


def create(settings):
    return MyAgent()
'''


def test_a_new_agent_is_one_file(place, monkeypatch):
    """Offered, asked about, checked, found by the service and opened in the terminal, and nothing else knows its name."""
    file = place.root / "extensions/my-agent/adapter.py"
    file.parent.mkdir(parents=True)
    file.write_text(NEW_AGENT)
    assert setup.main(["--yes", *QUIET]) == 0 and place.read()["brain"] == "claude-code"   # not there yet, so it is not offered
    place.found = ["myagent"]
    (place.root / "config/kiste.toml").unlink()
    answer(monkeypatch, "1", "", "2", "1", str(place.home / "work"), "y", "2", "n")
    assert setup.main(QUIET) == 0
    assert place.read()["brain"] == "my-agent"
    assert place.read()["my_agent"] == {"folder": str(place.home / "work"), "program": "/bin/myagent", "careful": "very"}
    s = setup.settings_now()
    monkeypatch.setattr(agent_setup.shutil, "which", lambda path: path)
    assert doctor.look_at_brain(s) == f"my-agent, works in {place.home / 'work'}"
    monkeypatch.setattr(agent_setup.AgentProgram, "logged_in", lambda *_: False)
    with pytest.raises(doctor.Wrong, match="not logged in: myagent signin"):
        doctor.look_at_brain(s)
    assert service.environment(Settings({"KISTE_MY_AGENT_PROGRAM": "/opt/y/myagent"}, root=place.root))["PATH"].startswith("/opt/y:")
    done = []
    monkeypatch.setattr(agent_setup.os, "chdir", lambda folder: done.append(str(folder)))
    monkeypatch.setattr(agent_setup.os, "execvp", lambda _, cmd: done.append(cmd))
    agent_setup.go_on(s, "s1", ["--x"])
    assert done == [str(place.home / "work"), ["/bin/myagent", "continue", "s1", "--x"]]


def test_a_broken_extension_is_not_in_the_way(place, capsys):
    for name, text in (("broken", "import nothing_like_this"), ("odd", "SETUP = 1"), ("plain", "")):
        (place.root / "extensions" / name).mkdir(parents=True)
        (place.root / "extensions" / name / "adapter.py").write_text(text)
    assert setup.main(["--yes", *QUIET]) == 0 and place.read()["brain"] == "claude-code"
    err = capsys.readouterr().err
    assert "extensions/broken does not work" in err and "extensions/odd does not work" in err and "plain" not in err


def test_an_agent_is_installed_and_logged_in(place, monkeypatch, capsys):
    place.found, ran = [], []

    def run(*cmd, **_):
        ran.append(cmd)
        place.found = ["claude"]
    monkeypatch.setattr(agent_setup, "run", run)
    monkeypatch.setattr(agent_setup.AgentProgram, "logged_in", lambda *_: False)
    assert setup.main(["--yes", "--brain", "claude-code", *QUIET]) == 0
    assert [c[0] for c in ran] == ["curl", "bash"] and ran[0][2] == "https://claude.ai/install.sh"
    assert place.read()["claude_code"]["program"] == "/bin/claude" and "claude auth login" in capsys.readouterr().out


@pytest.mark.parametrize("out,code,ok", [('{"loggedIn": true}', 0, True), ('{"loggedIn": false}', 0, False), ("", 1, False)])
def test_logged_in(tmp_path, out, code, ok):
    (tmp_path / "x").write_text(f"#!/bin/sh\n[ \"$*\" = 'auth status' ] || exit 9\necho '{out}'\nexit {code}\n")
    (tmp_path / "x").chmod(0o755)
    from kiste.adapters.brain import claude_code
    assert claude_code.SETUP.logged_in(str(tmp_path / "x")) == ok
    assert not claude_code.SETUP.logged_in(str(tmp_path / "missing"))


def test_model_on_this_computer(place):
    """Found by itself, also when there is no agent program."""
    place.found, place.models = [], {_openai_setup.SERVERS["Ollama"]: ["llama3.2:latest", "qwen3"]}
    assert setup.main(["--yes", *QUIET]) == 0
    assert place.read()["brain"] == "openai-compatible"
    assert place.read()["openai_compatible"] == {"url": _openai_setup.SERVERS["Ollama"], "model": "llama3.2:latest"}


def test_no_model_at_all(place, capsys):
    place.found = []
    assert setup.main(["--yes", *QUIET]) == 1 and "No language model" in capsys.readouterr().err
    assert not (place.root / ".env").exists()


def test_key_goes_into_env_only(place, monkeypatch, capsys):
    answer(monkeypatch, "1", "", "2", "2", "", "sk-secret", "gpt-x", "2", "n")
    assert setup.main(QUIET) == 0
    assert read_env(place.root / ".env")["KISTE_OPENAI_COMPATIBLE_KEY"] == "sk-secret"
    assert "sk-secret" not in (place.root / "config/kiste.toml").read_text() + capsys.readouterr().out


def test_weak_computer_gets_small_models(place):
    place.memory = 4
    setup.main(["--yes", *QUIET])
    assert (place.read()["stt"], place.read()["tts"]) == ("whisper", "piper")


def test_nobody_answers(place, monkeypatch, capsys):
    def end(_):
        raise EOFError
    monkeypatch.setattr("builtins.input", end)
    assert setup.main(QUIET) == 1 and "--yes" in capsys.readouterr().err


# ---- A wrong answer is noticed right away, not after the last question

def test_a_wrong_folder_is_asked_again_at_once(place, monkeypatch, capsys):
    """/Useers instead of /Users: it only failed after all questions, and everything had to be typed again."""
    (place.home / "file").write_text("")
    locked = place.home / "locked"
    locked.mkdir(mode=0o500)
    good = place.home / "my work"
    rest = answer(monkeypatch, "1", "", "2", "1", str(locked / "a/b"), str(place.home / "file/x"), "~nobody-here/x",
                  str(place.home / "kitse/work"), "n", str(good).replace(" ", "\\ "), "2", "n")
    assert setup.main(QUIET) == 0 and next(rest, None) is None
    shown = capsys.readouterr().out
    assert f"There is no {locked / 'a'}, and you may not create it" in shown and "is a file" in shown
    assert not (place.home / "kitse").exists() and good.is_dir() and place.read()["claude_code"]["folder"] == str(good)


def test_a_wrong_option_ends_before_the_questions_go_on(place, monkeypatch, capsys):
    (place.home / "file").write_text("")
    for option, value in (("--folder", str(place.home / "file/x")), ("--brain", "clod"), ("--program", "/no/claude"), ("--url", "localhost:1/v1")):
        answer(monkeypatch, "1", "", "")
        more = ["--brain", "openai-compatible"] if option == "--url" else []
        assert setup.main([option, value, *more, *QUIET]) == 1
        assert "ERROR" in capsys.readouterr().err and not (place.root / ".env").exists()


def test_folders_a_mac_protects(place, monkeypatch):
    monkeypatch.setattr(setup.sys, "platform", "darwin")
    assert "macOS protects" in setup.about_folder("~/Documents/notes")[1] and not setup.about_folder("~/notes")[1]
    assert "everything you have" in setup.about_folder("~")[1]


def test_address_key_and_model_are_tried_at_once(place, monkeypatch, capsys):
    url = "https://api.example.com/v1"

    def models_at(address, key="", timeout=3):
        return (0, []) if address != url else (200, [f"gpt-{i}" for i in range(20)]) if key == "right" else (401, [])
    monkeypatch.setattr(_openai_setup, "models_at", models_at)
    rest = answer(monkeypatch, "1", "", "2", "2", "api.example.com", "https://api.exmaple.com/v1", "n", url, "", "wrong", "n", "right", "gtp-7", "n", "gpt-7", "2", "n")
    assert setup.main(QUIET) == 0 and next(rest, None) is None
    shown = capsys.readouterr().out
    assert "has to begin with" in shown and "Nobody answers" not in shown and "It wants a key" in shown
    assert place.read()["openai_compatible"] == {"url": url, "model": "gpt-7"}
    assert read_env(place.root / ".env")["KISTE_OPENAI_COMPATIBLE_KEY"] == "right"


def test_v1_is_added_and_a_key_stays_with_its_address(place, monkeypatch):
    seen = []

    def models_at(address, key="", timeout=3):
        seen.append((address, key))
        return (200, ["m"]) if address.endswith("/v1") else (404, []) if "1143" not in address else (0, [])
    monkeypatch.setattr(_openai_setup, "models_at", models_at)
    assert _openai_setup.about_address("https://one.example/v1/chat/completions/") == ("https://one.example/v1", "")
    answer(monkeypatch, "1", "", "2", "openai-compatible", "x")
    monkeypatch.setenv("KISTE_OPENAI_COMPATIBLE_KEY", "secret-one")
    monkeypatch.setenv("KISTE_OPENAI_COMPATIBLE_URL", "https://one.example/v1")
    monkeypatch.setattr(setup.Ask, "secret", lambda self, question, check: check("two")[0])
    o = setup.options(["--brain", "openai-compatible", "--url", "https://two.example", "--model", "m"])
    out = setup.choose_brain(setup.Ask(False), o, setup.settings_now())
    assert (out["openai_compatible.url"], out["openai_compatible.key"]) == ("https://two.example/v1", "two")
    assert not [x for x in seen if "two.example" in x[0] and x[1] == "secret-one"]


def test_an_older_server_on_the_port_is_named(place, monkeypatch, capsys):
    """It answered for the new one and refused the new token: "HTTP Error 401" was all one got to see."""
    class Old(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            self.send_response(200 if self.path == "/health" or self.headers["Authorization"] == "Bearer old" else 401)
            self.end_headers()
            self.wfile.write(b'{"ok": true}')

        def log_message(self, *_):
            pass
    old = http.server.HTTPServer(("127.0.0.1", 0), Old)
    threading.Thread(target=old.serve_forever, daemon=True).start()
    monkeypatch.undo()
    monkeypatch.setenv("KISTE_TOKEN", "old")
    client = setup.Client(Settings({"KISTE_TOKEN": "new", "KISTE_PORT": str(old.server_port)}))
    assert client.healthy() and not client.accepted()
    assert setup.Client(Settings({"KISTE_TOKEN": "old", "KISTE_PORT": str(old.server_port)})).accepted()
    if shutil.which("lsof"):
        assert f"({os.getpid()})" in setup.who_listens(old.server_port)
    old.shutdown()


def test_refused_token_ends_with_an_explanation(place, monkeypatch, capsys):
    monkeypatch.setattr(setup.Client, "accepted", lambda *_: False)
    monkeypatch.setattr(setup, "who_listens", lambda port: "Python (4711)")
    assert setup.main(["--yes", "--no-autostart"]) == 1
    said = capsys.readouterr().err
    assert "Python (4711)" in said and "{" not in said


def test_token_in_the_shell_does_not_win(place, monkeypatch):
    monkeypatch.setenv("KISTE_TOKEN", "from the shell")
    (place.root / ".env").write_text("KISTE_TOKEN=mine\n")
    assert setup.settings_now().str("token") == "mine"


def test_box_and_iphone_follow_when_wanted(place, monkeypatch):
    order = []
    monkeypatch.setattr(phone, "possible", lambda _: True)
    monkeypatch.setattr(usb, "main", lambda _: order.append("box") or 1)   # the phone does not need the box
    monkeypatch.setattr(phone, "main", lambda _: order.append("phone") or 0)
    for box, iphone, want in (("y", "y", ["box", "phone"]), ("n", "y", ["phone"]), ("y", "n", ["box"])):
        order.clear()
        answer(monkeypatch, "1", "", "1", "1", "", "2", box, iphone)
        assert setup.main(QUIET) == 0 and order == want


@pytest.mark.parametrize("args, answers, want", [([], ["n", "y"], True), ([], ["n", "n"], False), (["--no-box"], [], False), (["--no-box", "--app"], [], True)])
def test_the_app_for_a_mac(place, monkeypatch, args, answers, want):
    order = []
    monkeypatch.setattr(setup.sys, "platform", "darwin")
    monkeypatch.setattr(setup, "address", lambda port: "http://mac.local")
    monkeypatch.setattr(app, "main", lambda _: order.append("app") or 1)   # nor does the server need the app
    left = answer(monkeypatch, "1", "", "1", "1", "", "2", *answers)
    assert setup.main([*QUIET, *args]) == 0 and order == ["app"] * want and next(left, None) is None


def test_opened_by_the_app_it_connects_the_app(place, monkeypatch, capsys):
    """client/desktop/src/terminal.rs: whoever comes from the app is not asked whether they want it."""
    connected = []
    monkeypatch.setattr(setup.sys, "platform", "darwin")
    monkeypatch.setattr(setup, "address", lambda port: "http://mac.local")
    monkeypatch.setenv("KISTE_FROM_APP", "1")
    monkeypatch.setattr(app, "main", lambda _: pytest.fail("it is there already"))
    monkeypatch.setattr(app, "connect", lambda s: connected.append(s.str("token")))
    left = answer(monkeypatch, "2", "", "1", "1", "", "2", "n")   # the last one: the box
    assert setup.main(QUIET) == 0 and connected == [setup.settings_now().str("token")] and connected[0] and next(left, None) is None
    said = capsys.readouterr().out
    assert "Wo steht dieser Computer?" in said and "Die App ist jetzt verbunden" in said


def test_no_to_the_autostart_removes_an_old_one(place, monkeypatch):
    gone = []
    fake = argparse.Namespace(available=lambda: True, installed=lambda: ["server"], uninstall=lambda: gone.append(1))
    monkeypatch.setattr(service, "autostart", lambda: fake)
    answer(monkeypatch, "1", "", "2", "1", "", "2", "n", "n")
    assert setup.main(["--no-test"]) == 0 and gone == [1]


def test_answers_survive_a_later_failure(place, monkeypatch, capsys):
    def broken(*_):
        raise OSError(28, "No space left on device")
    monkeypatch.setattr(agent_setup.AgentProgram, "prepare", broken)
    assert setup.main(["--yes", "--name", "Anna", *QUIET]) == 1
    assert "No space left" in capsys.readouterr().err and place.read()["owner"]["name"] == "Anna"


def test_every_setting_can_be_changed_and_keeps_its_explanation():
    text, table = (ROOT / "config.example/kiste.toml").read_text(), ""
    for head, name in re.findall(r"^(?:\[(\w+)\]|# (\w+) = )", text, re.M):
        if head:
            table = head + "."
            continue
        key = table + name
        changed = setup.put(text, key, "x")
        assert setup.put(changed, key, "x") == changed
        found = tomllib.loads(changed)
        for part in key.split("."):
            found = found[part]
        a, b = text.splitlines(), changed.splitlines()
        assert found == "x" and len(a) == len(b) and sum(x != y for x, y in zip(a, b)) == 1, key


# ------------------------------------------------------------------ autostart

def settings(place, **env):
    return Settings({"KISTE_TTS": "pocket", "KISTE_CLAUDE_CODE_PROGRAM": "/opt/x/claude", **env}, root=place.root)


def test_launchd(place, monkeypatch):
    calls = []
    monkeypatch.setattr(service.subprocess, "run", lambda cmd, **_: calls.append(cmd) or subprocess.CompletedProcess(cmd, int(cmd[1] == "print")))
    s, mac = settings(place), service.Launchd()
    mac.install(service.programs(s), service.environment(s), awake=True)
    p = plistlib.loads((mac.folder / "kiste.server.plist").read_bytes())
    assert p["ProgramArguments"][:2] == ["/usr/bin/caffeinate", "-s"] and p["ProgramArguments"][-3:] == ["kiste", "serve", "--alone"]
    assert p["KeepAlive"] and p["WorkingDirectory"] == str(place.root) and p["EnvironmentVariables"]["PATH"].startswith("/opt/x:")
    assert mac.installed() == ["pocket-tts", "server"] and sum(c[1] == "bootstrap" for c in calls) == 2
    mac.uninstall()
    assert mac.installed() == []


def test_serve_in_a_window_brings_the_voice(place, monkeypatch, capsys):
    """Without autostart nobody started Pocket TTS, and only the simple voice spoke."""
    port = 20000 + os.getpid() % 20000
    settings = Settings({"KISTE_TTS": "pocket", "KISTE_POCKET_URL": f"http://127.0.0.1:{port}"})
    with serve.voice(settings) as started:
        assert started is None and "missing" in capsys.readouterr().out
    (place.root / "bin").mkdir()
    (place.root / "bin/pocket-tts").write_text(f"#!/bin/sh\nexec python3 -m http.server {port} --bind 127.0.0.1\n")
    (place.root / "bin/pocket-tts").chmod(0o755)
    with serve.voice(settings) as started:
        for _ in range(100):
            if serve.taken(port):
                break
            time.sleep(0.1)
        assert started.poll() is None
        with serve.voice(settings) as second:   # it runs already
            assert second is None
    assert started.poll() is not None and not serve.taken(port)
    with serve.voice(Settings({"KISTE_TTS": "piper"})) as started:
        assert started is None


def test_systemd(place, monkeypatch):
    calls = []
    monkeypatch.delenv("XDG_CONFIG_HOME", raising=False)
    monkeypatch.setattr(service.subprocess, "run", lambda cmd, **_: calls.append(list(cmd)) or subprocess.CompletedProcess(cmd, 0))
    s, linux = settings(place, KISTE_CLAUDE_CODE_PROGRAM="/opt/100% $x/claude"), service.Systemd()
    linux.install(service.programs(s), service.environment(s))
    unit = (linux.folder / "kiste-server.service").read_text()
    assert 'Environment="PATH=/opt/100%% $x:' in unit and f'ExecStart="{place.root}/.venv/bin/python" "-m" "kiste" "serve" "--alone"' in unit
    assert ["loginctl", "enable-linger"] in calls and linux.installed() == ["pocket-tts", "server"]
    linux.uninstall()
    assert linux.installed() == []


# ------------------------------------------------------------------ the others

def test_every_command_exists_and_explains_itself(capsys, monkeypatch):
    monkeypatch.setattr(command.os, "chdir", lambda _: None)
    monkeypatch.setattr(command, "read_env", lambda _: {})
    for name in command.COMMANDS:
        assert f"    kiste {name} " in command.__doc__
        monkeypatch.setattr("sys.argv", ["kiste", name, "--help"])
        if name != "setup":   # argparse
            assert command.main() == 0 and f"kiste {name}" in capsys.readouterr().out.replace("kiste.", "kiste "), name
    monkeypatch.setattr("sys.argv", ["kiste", "dance"])
    assert command.main() == 2


def test_doctor_shows_the_others_when_one_check_breaks(monkeypatch, capsys):
    def broken(_):
        raise RuntimeError("bang")
    monkeypatch.setattr(doctor, "CHECKS", {"A": broken, "B": lambda _: "good"})
    assert doctor.main([]) == 1
    assert capsys.readouterr().out.startswith("!!  A: RuntimeError: bang\nok  B: good\n")


def test_doctor_finds_what_is_missing(place, monkeypatch):
    monkeypatch.setattr(doctor, "Client", lambda _s: argparse.Namespace(healthy=lambda: False, version=lambda: None))
    found = {name: (ok, text) for name, ok, text in doctor.results(settings(place, KISTE_TTS="piper"))}
    assert not found["Settings"][0] and not found["Token"][0] and not found["Server"][0]
    assert "kiste setup" in found["Voice"][1] and "kiste logs" in found["Server"][1] and found["Disk"][1]


def test_update_keeps_own_work(place, monkeypatch, capsys):
    for who in ("AUTHOR", "COMMITTER"):
        monkeypatch.setenv(f"GIT_{who}_NAME", "t")
        monkeypatch.setenv(f"GIT_{who}_EMAIL", "t@localhost")
    real, done, apps = subprocess.run, [], []
    git = lambda where, *a: real(["git", "-C", str(where), *a], check=True, capture_output=True)
    origin, mine = place.home / "origin", place.home / "mine"
    origin.mkdir()
    git(origin, "init", "-q", "-b", "main")
    (origin / "a").write_text("1")
    git(origin, "add", ".")
    git(origin, "commit", "-qm", "one")
    git(place.home, "clone", "-q", str(origin), str(mine))
    monkeypatch.setattr(update, "ROOT", mine)
    monkeypatch.setattr(update.usb, "newest", lambda dist: True)
    monkeypatch.setattr(app, "installed", lambda: True)
    monkeypatch.setattr(app, "get", lambda *a: apps.append(a) or 1)
    monkeypatch.setattr(update.subprocess, "run",
                        lambda cmd, **k: real(cmd, **k) if cmd[0] == "git" else done.append(cmd) or subprocess.CompletedProcess(cmd, 0))
    assert update.main([]) == 0 and "nothing new" in capsys.readouterr().out and not done
    git(mine, "switch", "-qc", "own")
    (mine / "b").write_text("mine")
    git(mine, "add", ".")
    git(mine, "commit", "-qm", "my change")
    (origin / "a").write_text("2")
    git(origin, "commit", "-qam", "two")
    (mine / "a").write_text("x")
    assert update.main([]) == 1 and "not committed" in capsys.readouterr().out
    git(mine, "checkout", "a")
    assert update.main([]) == 0 and (mine / "a").read_text() == "2" and (mine / "b").exists() and done[-1][-1] == "restart"
    assert apps == [("--quiet",)] * 2, "the app as well, and it does not matter if that fails"


def test_update_without_git_says_what_to_do(place, monkeypatch, capsys):
    """"Unpack the new version over it" helped nobody. The commands are tried out here, only the last one is not."""
    root = place.home / "it's mine"
    (root / "pyproject.toml").write_text('[project]\nversion = "0.1.0"')
    (root / "config").mkdir(exist_ok=True)
    (root / "config/kiste.toml").write_text("mine")
    (root / ".env").write_text("KISTE_TOKEN=secret")
    origin = place.home / "origin"
    origin.mkdir()
    for args in (["init", "-q", "-b", "main"], ["-c", "user.name=t", "-c", "user.email=t@localhost", "commit", "-q", "--allow-empty", "-m", "new"]):
        subprocess.run(["git", "-C", str(origin), *args], check=True)
    monkeypatch.setenv("KISTE_REPO", str(origin))
    assert update.main([]) == 1
    said, commands = capsys.readouterr().out.split("\n\n", 1)
    assert "Kiste 0.1.0" in said and "secret" not in commands
    lines = commands.strip().splitlines()
    assert lines[0] == "kiste uninstall" and lines[-1].endswith("install.ps1" if os.name == "nt" else "&& ./install.sh")
    shell = ["powershell", "-NoProfile", "-Command", "$ErrorActionPreference='Stop'\n"] if os.name == "nt" else ["bash", "-ec", ""]
    subprocess.run([*shell[:-1], shell[-1] + "\n".join(lines[1:-1])], check=True, capture_output=True)
    assert (root / ".git").exists() and (root / "config/kiste.toml").read_text() == "mine" and (root / ".env").exists()
    assert (place.home / "it's mine-old/config/kiste.toml").exists()
    assert re.search(r'^REPO=.*?(https://[^}"]+)', SCRIPT, re.M)[1] == update.REPO


def test_which_version(tmp_path, monkeypatch, capsys):
    """Nobody could see which version the server is, and after an update the old one may still be running."""
    assert version.here(tmp_path) == "unknown"
    (tmp_path / "pyproject.toml").write_text('[project]\nversion = "1.2.3"')
    assert version.here(tmp_path) == "1.2.3"
    for args in (["init", "-q"], ["add", "."], ["-c", "user.name=t", "-c", "user.email=t@localhost", "commit", "-qm", "one"]):
        subprocess.run(["git", "-C", str(tmp_path), *args], check=True)
    mine = version.here(tmp_path)
    assert re.fullmatch(r"1\.2\.3 \([0-9a-f]{7,}, \d{4}-\d\d-\d\d\)", mine)
    (tmp_path / "pyproject.toml").write_text('[project]\nversion = "1.2.4"')
    assert version.here(tmp_path).startswith("1.2.4 (") and version.here(tmp_path).endswith(", changed)")
    assert version.both(None, tmp_path) == version.both(version.here(tmp_path), tmp_path) == version.here(tmp_path)
    assert "still runs 1.2.3" in version.both(mine, tmp_path) and "kiste restart" in version.both(mine, tmp_path)
    monkeypatch.setattr("kiste.client.Client.version", lambda _self: "0.0.1")
    monkeypatch.setattr("sys.argv", ["kiste", "--version"])
    monkeypatch.chdir(tmp_path)
    assert command.main() == 0 and "still runs 0.0.1" in capsys.readouterr().out


@pytest.mark.parametrize("answer,ok,text", [((200, ["qwen", "llama:latest"]), True, "llama at"), ((200, ["qwen"]), False, "for example qwen"),
                                            ((401, []), False, "does not list")])
def test_doctor_asks_for_the_models(place, monkeypatch, answer, ok, text):
    """It took the answer for the list itself and was always red."""
    monkeypatch.setattr(_openai_setup, "models_at", lambda *_: answer)
    s = settings(place, KISTE_BRAIN="openai-compatible", KISTE_OPENAI_COMPATIBLE_MODEL="llama")
    if ok:
        assert text in doctor.look_at_brain(s)
    else:
        with pytest.raises(doctor.Wrong, match=text):
            doctor.look_at_brain(s)


def test_update_is_finished_the_next_time(place, monkeypatch, capsys):
    """The new code was there, but its packages and the restart were missing, and a second call said: nothing new."""
    for who in ("AUTHOR", "COMMITTER"):
        monkeypatch.setenv(f"GIT_{who}_NAME", "t")
        monkeypatch.setenv(f"GIT_{who}_EMAIL", "t@localhost")
    real, done, uv = subprocess.run, [], [1, 0]
    git = lambda where, *a: real(["git", "-C", str(where), *a], check=True, capture_output=True)
    origin, mine = place.home / "origin", place.home / "mine"
    origin.mkdir()
    git(origin, "init", "-q", "-b", "main")
    git(origin, "commit", "-q", "--allow-empty", "-m", "one")
    git(place.home, "clone", "-q", str(origin), str(mine))
    git(origin, "commit", "-q", "--allow-empty", "-m", "two")
    monkeypatch.setattr(update, "ROOT", mine)
    monkeypatch.setattr(update.usb, "newest", lambda _: (_ for _ in ()).throw(update.usb.Stop("the download is damaged")))

    def run(cmd, **k):
        if cmd[0] == "git":
            return real(cmd, **k)
        done.append(cmd[-1])
        return subprocess.CompletedProcess(cmd, uv.pop(0) if cmd[0] == "uv" else 0)
    monkeypatch.setattr(update.subprocess, "run", run)
    assert update.main([]) == 1 and done == ["--no-dev"]
    assert update.main([]) == 1 and done == ["--no-dev", "--no-dev", "restart"] and "damaged" in capsys.readouterr().out
    assert update.main([]) == 1 and len(done) == 3
