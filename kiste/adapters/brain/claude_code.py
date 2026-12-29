"""Claude Code on this computer, in a folder of your choice, with your login, files, tools and memory.

[claude_code]
folder    where it works, its CLAUDE.md there applies (default: your home folder)
program   default ~/.local/bin/claude
model     empty = the default from ~/.claude/settings.json
effort    low | medium | high | xhigh | max, empty = default
timeout   seconds
"""
import logging
import subprocess
import tempfile
import uuid
from pathlib import Path

from kiste.agent_setup import AgentProgram
from kiste.contracts import Capabilities
from kiste.settings import WINDOWS

from . import _claude

log = logging.getLogger("kiste.claude")

SETUP = AgentProgram(
    "claude-code", "Claude Code", "claude", "https://code.claude.com", login="auth login", status="auth status", denies='"loggedIn": false',
    installer="https://claude.ai/install.sh",
    installer_windows="https://claude.ai/install.ps1", needs="needs an account with Anthropic", resume_with="--resume {session}")


def _command_lines():
    """The arguments of every running program."""
    if WINDOWS:
        from kiste.windows import command_lines
        yield from command_lines("claude.exe")
    elif Path("/proc/self/cmdline").exists():
        for file in Path("/proc").glob("[0-9]*/cmdline"):
            try:
                yield file.read_bytes().decode("utf-8", "replace").split("\0")
            except OSError:
                continue
    else:   # macOS
        try:
            out = subprocess.run(["ps", "-axww", "-o", "args="], capture_output=True, text=True, errors="replace", timeout=5)
        except (OSError, subprocess.TimeoutExpired):
            return
        yield from (line.split() for line in out.stdout.splitlines())


def open_in_terminal(session: str) -> bool:
    """True if someone has this conversation open in an interactive `claude` (not -p)."""
    return any(session in args and "-p" not in args and any(a.endswith(("claude", "claude.exe")) for a in args[:2])
               for args in _command_lines())


class ClaudeCode:
    capabilities = Capabilities(sessions=True, tools=True, follow_ups=True, forks=True)

    def __init__(self, binary, folder, model, effort, timeout, usage):
        self.binary, self.folder, self.model, self.effort, self.timeout = binary, folder, model, effort, timeout
        self._usage = usage

    def command(self, turn, session: str) -> list[str]:
        cmd = [self.binary, "-p", "--output-format", "stream-json", "--verbose", "--permission-mode", "auto",
               "--append-system-prompt", turn.instructions]
        cmd += ["--resume", session] if turn.session else ["--session-id", session]
        if turn.session and turn.fork:
            cmd.append("--fork-session")
        elif turn.session and open_in_terminal(session):
            # An interactive `claude --resume` holds this session; writing to it too would split the
            # transcript into two branches. Continue in a copy instead (Done carries its id).
            log.info("session %s open in a terminal, forking", session)
            cmd.append("--fork-session")
        if not turn.session and turn.title:
            cmd += ["--name", turn.title]
        if self.model:
            cmd += ["--model", self.model]
        if self.effort:
            cmd += ["--effort", self.effort]
        log.info("claude %s session %s", "resume" if turn.session else "new", session)
        if turn.follow_ups:   # the question comes as the first message
            return [*cmd, "--input-format", "stream-json"]
        return [*cmd, "--", turn.text]   # after "--", or "- milk" would be an unknown option

    def ask(self, turn):
        session = turn.session or str(uuid.uuid4())
        return _claude.run(self.command(turn, session), self.folder, self.timeout, self._usage, session=session,
                           text=turn.text if turn.follow_ups else None, follow_ups=turn.follow_ups)

    def _without_tools(self, instructions: str) -> list[str]:
        cmd = [self.binary, "-p", "--output-format", "stream-json", "--verbose", "--tools", "", "--strict-mcp-config",
               "--setting-sources", "", "--disable-slash-commands", "--no-session-persistence",
               "--system-prompt", instructions]
        return [*cmd, "--model", self.model] if self.model else cmd

    def read(self, turn):
        return _claude.run(self._without_tools(turn.instructions), tempfile.gettempdir(), self.timeout, self._usage, text=turn.text)

    def quick(self, instructions, text):
        cmd = [*self._without_tools(instructions), "--effort", "low", "--input-format", "stream-json"]
        return _claude.run(cmd, tempfile.gettempdir(), self.timeout, self._usage, text=text)

    def usage(self, refresh=False):
        return self._usage.snapshot(refresh)


def create(settings):
    return ClaudeCode(_claude.binary(settings), str(settings.path("claude_code.folder", Path.home())),
                      settings.str("claude_code.model"), settings.str("claude_code.effort", "medium"),
                      settings.int("claude_code.timeout", 600), _claude.usage_for(settings))
