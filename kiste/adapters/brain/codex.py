"""OpenAI Codex on this computer, in a folder of your choice, with your login (`codex login`), files, tools and MCP
servers. An AGENTS.md in the folder applies.

[codex]
folder    where it works (default: your home folder)
program   default: `codex` from the PATH
model     empty = the default from ~/.codex/config.toml
sandbox   read-only (default) | workspace-write | danger-full-access: what its commands may do. Nobody can approve
          anything while talking, so whatever the sandbox forbids simply fails
timeout   seconds

Checked with Codex 0.179. Ubuntu since 24.04 forbids its sandbox (kernel.apparmor_restrict_unprivileged_userns): every
command then fails with "bwrap: ... Operation not permitted". Allow it for bwrap with an AppArmor profile.
"""
import json
import logging
import os
import re
import shutil
from pathlib import Path

from kiste.agent_process import AgentProcess
from kiste.agent_setup import AgentProgram, Switch
from kiste.contracts import BrainError, Capabilities, Done, Say, Working

log = logging.getLogger("kiste.codex")

SETUP = AgentProgram(
    "codex", "Codex", "codex", "https://developers.openai.com/codex/cli", login="login", status="login status", resume_with="resume {session}",
    switches=(Switch("sandbox", "May it change files in this folder? Without that it only reads", yes="workspace-write", no="read-only"),))

LIMIT = re.compile(r"(usage|rate|spend\w*).{0,20}limit|quota|\b429\b", re.I)
SANDBOXES = ("read-only", "workspace-write", "danger-full-access")
QUIET = ("agent_message", "reasoning", "error", "todo_list")   # everything else is a tool at work


def error(message: str) -> BrainError:
    if "no rollout found" in message:
        return BrainError("session_lost", message)
    return BrainError("limit" if LIMIT.search(message) else "failed", f"Codex: {message[:500]}")


class Codex:
    capabilities = Capabilities(sessions=True, tools=True, forks=True)

    def __init__(self, program, folder, model, sandbox, timeout):
        self.program, self.folder, self.model, self.sandbox, self.timeout = program, folder, model, sandbox, timeout

    def command(self, turn) -> list[str]:
        cmd = [self.program, "exec", "--json", "--skip-git-repo-check", "--sandbox", self.sandbox, "--cd", self.folder,
               "-c", 'approval_policy="never"', "-c", f"developer_instructions={json.dumps(turn.instructions)}"]
        if self.model:
            cmd += ["--model", self.model]
        if turn.session:
            cmd += ["fork" if turn.fork else "resume", turn.session]
        return [*cmd, "--", turn.text]

    def ask(self, turn):
        session, failure = turn.session, ""
        with AgentProcess(self.command(turn), self.folder, self.timeout) as agent:
            for event in agent:
                kind, item = event.get("type"), event.get("item") or {}
                if kind == "thread.started":
                    session = event.get("thread_id")
                elif kind == "item.completed" and item.get("type") == "agent_message":
                    yield Say(item.get("text") or "")
                elif kind == "item.started" and item.get("type") not in QUIET:
                    yield Working(item.get("type") or "")
                elif kind == "turn.failed":
                    failure = (event.get("error") or {}).get("message") or "failed"
        if agent.timed_out.is_set():
            raise BrainError("timeout")
        if turn.session and turn.fork and agent.code == 2 and not failure:   # an old Codex that does not know `exec fork`
            raise BrainError("session_lost", agent.stderr.strip()[-500:])
        if failure or agent.code:
            raise error(failure or agent.stderr.strip()[-500:] or f"exit {agent.code}")
        yield Done(session)


def create(settings):
    sandbox = settings.str("codex.sandbox", "read-only")
    if sandbox not in SANDBOXES:
        raise ValueError(f"codex.sandbox = {sandbox!r}, expected one of {', '.join(SANDBOXES)}")
    program = settings.str("codex.program")
    program = str(settings.path("codex.program", "")) if os.path.dirname(program) else shutil.which(program or "codex") or "codex"
    return Codex(program, str(settings.path("codex.folder", Path.home())), settings.str("codex.model"), sandbox,
                 settings.int("codex.timeout", 600))
