"""Installing, logging in and checking an agent that is a program on this computer. Knows no agent by name: each one describes itself in its adapter,
as SETUP = AgentProgram(...), see BrainSetup in contracts.py. Also the questions that several brains ask."""
from __future__ import annotations

import os
import shlex
import shutil
import subprocess
import sys
from dataclasses import dataclass
from pathlib import Path

from .contracts import FOUND, INSTALL, Offer
from .settings import BRAIN, ROOT, WINDOWS, Settings
from .terminal import Ask, Stop, say, show, tr

PROTECTED = ("Documents", "Desktop", "Downloads", "Library/Mobile Documents")   # by macOS, the last one is iCloud


def run(*cmd: str, **more) -> None:
    subprocess.run(cmd, check=True, **more)


def program(name: str) -> str:
    places = (Path.home() / ".local/bin", Path("/opt/homebrew/bin"), Path("/usr/local/bin"))
    return shutil.which(name) or shutil.which(name, path=os.pathsep.join(map(str, places))) or ""


def about_folder(typed: str) -> tuple[str, str]:
    """The folder that is meant, and what speaks against it. Creates nothing yet."""
    try:
        if WINDOWS:   # there \ is part of the path, and copied as a path it has quotation marks
            typed = typed.strip().strip('"')
        elif len(parts := shlex.split(typed)) == 1:   # dragged from the Finder into the terminal: My\ Notes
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
        folder = ask.text("In which folder does it work? If you have notes or a second brain already, take that folder. If not, a new one is fine",
                          before or str(Path.home() / "notes"), about_folder, o.folder, folder=True)
        try:
            Path(folder).mkdir(parents=True, exist_ok=True)
            return folder
        except OSError as e:
            if ask.yes or o.folder:
                raise Stop(f"{folder}: {e.strerror}") from None
            show(f"{folder}: {e.strerror}")


@dataclass(frozen=True)
class Switch:
    """A setting with two values, asked as a question for yes or no."""
    key: str
    question: str
    yes: str
    no: str


@dataclass(frozen=True)
class AgentProgram:
    brain: str                         # name of the adapter; its table in kiste.toml has `folder` and `program`
    title: str
    command: str
    website: str
    login: str                         # arguments that log in
    status: str                        # arguments that fail if nobody is logged in ...
    denies: str = ""                   # ... or print this
    installer: str = ""                # address of a script for bash. "" = the user has to do it
    installer_windows: str = ""        # the same for PowerShell
    needs: str = ""                    # said before it is installed
    resume_with: str = ""              # arguments that go on with the conversation {session} in the terminal
    switches: tuple[Switch, ...] = ()
    names: tuple[str, ...] = ()

    def _key(self, name: str) -> str:
        return f"{self.brain.replace('-', '_')}.{name}"

    @property
    def _script(self) -> str:
        return self.installer_windows if WINDOWS else self.installer

    @property
    def hint(self) -> str:
        return f"{self.title} ({self.website})"

    def logged_in(self, path: str) -> bool:
        try:
            r = subprocess.run([path, *self.status.split()], capture_output=True, text=True, timeout=30, stdin=subprocess.DEVNULL)
        except (OSError, subprocess.TimeoutExpired):
            return False
        return r.returncode == 0 and not (self.denies and self.denies in r.stdout)

    def offers(self) -> list[Offer]:
        if path := program(self.command):
            note = "ready" if self.logged_in(path) else "found, you still have to log in"
            return [Offer(self.brain, self.title, note, FOUND, ready=True)]
        return [Offer(self.brain, self.title, f"gets installed now, {tr(self.needs)}" if self.needs else "gets installed now", INSTALL)] if self._script else []

    def questions(self, ask: Ask, options, now: Settings, name: str) -> dict:
        path = os.path.abspath(shutil.which(options.program)) if options.program else program(self.command)
        if not path and not self._script:
            raise Stop(f"{self.title} is missing: {self.website}")
        out = {"brain": self.brain, self._key("folder"): choose_folder(ask, options, now.str(self._key("folder"))), self._key("program"): path}
        for s in self.switches:
            out[self._key(s.key)] = s.yes if ask.on(s.question, now.str(self._key(s.key)) != s.no) else s.no
        return out

    def prepare(self, ask: Ask, now: Settings) -> dict:
        path, out = now.str(self._key("program")), {}
        if not path:
            say(self.title)
            script = ROOT / f"data/{self.command}-install.{'ps1' if WINDOWS else 'sh'}"
            run("curl", "-fsSL", self._script, "-o", str(script))
            run(*(("powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File") if WINDOWS else ("bash",)), str(script))
            path = program(self.command)
            if not path:
                raise Stop(f"{self.title} is installed, but not in ~/.local/bin. Open a new terminal and run kiste setup again")
            out = {self._key("program"): path}
        if not self.logged_in(path):
            if ask.yes:
                show(f"Not logged in yet. Do that before the first question: {f'{self.command} {self.login}'}")
            else:
                say(f"Log in to {self.title}")
                subprocess.run([path, *self.login.split()])
        return out

    def _path(self, settings: Settings) -> str:
        return str(Path(settings.str(self._key("program")) or program(self.command) or self.command).expanduser())

    def check(self, settings: Settings) -> str:
        path, folder = self._path(settings), settings.path(self._key("folder"), Path.home())
        if not shutil.which(path):
            raise Stop(f"the program of {self.brain} is missing: kiste setup")
        if not folder.is_dir():
            raise Stop(f"its folder {folder} does not exist")
        if not self.logged_in(path):
            raise Stop(f"not logged in: {self.command} {self.login}")
        return f"{self.brain}, works in {folder}"

    def resume(self, settings: Settings, session: str) -> tuple[Path, list[str]] | None:
        if not self.resume_with:
            return None
        return settings.path(self._key("folder"), Path.home()), [self._path(settings), *self.resume_with.format(session=session).split()]


def go_on(settings: Settings, session: str, args: list[str]) -> None:
    """Becomes the agent program with this conversation, for `voice-resume`."""
    from . import registry
    setup = registry.setup_of(settings.str("brain", BRAIN), settings)
    if not (how := setup and setup.resume(settings, session)):
        raise Stop(f"{settings.str('brain', BRAIN)} cannot go on in the terminal.")
    folder, cmd = how
    os.chdir(folder)
    if WINDOWS:   # it cannot be replaced there
        sys.exit(subprocess.run([*cmd, *args]).returncode)
    os.execvp(cmd[0], [*cmd, *args])
