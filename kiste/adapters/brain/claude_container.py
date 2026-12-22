"""Claude Code locked into a container of its own, one per question: no files, home folder, memory, MCP servers or shell.
Its only tool is the web search, which runs at Anthropic and not in the home network. Made for the kids mode.
Only on Linux: the container uses the Claude Code of this computer. Get the image once: docker pull debian:trixie-slim

[claude_container]
token     its own login, from `claude setup-token`; without it the brain is not ready. A secret, so it belongs in .env:
          KISTE_CLAUDE_CONTAINER_TOKEN=...
model, image, timeout
"""
import os
import subprocess
import sys
import uuid
from contextlib import closing
from pathlib import Path

from kiste import registry
from kiste.contracts import Capabilities, Done
from kiste.settings import timezone

from . import _claude

CA_FILE = "/etc/ssl/certs/ca-certificates.crt"


class ClaudeContainer:
    capabilities = Capabilities(web=True, isolated=True)

    def __init__(self, binary, token, model, image, timeout, usage, lang):
        self.binary, self.token, self.model, self.image, self.timeout = binary, token, model, image, timeout
        self._usage, self.lang = usage, lang

    def ready(self) -> bool:
        return bool(self.token) and sys.platform == "linux"

    def command(self, turn, name) -> list[str]:
        text = self.lang.with_history(turn.history, turn.text) if turn.history else turn.text
        claude = str(Path(self.binary).resolve())   # the link points to a new file after every update of Claude Code
        return [
            "docker", "run", "--rm", "--init", "--name", name, "--pull", "never",
            "--read-only", "--tmpfs", "/home/kid:mode=1777", "--tmpfs", "/tmp:mode=1777",
            "--user", "65534:65534", "--cap-drop", "ALL", "--security-opt", "no-new-privileges",
            "--memory", "1g", "--pids-limit", "200", "--log-driver", "none",
            "-v", f"{claude}:/usr/local/bin/claude:ro", "-v", f"{CA_FILE}:{CA_FILE}:ro",
            "-e", "HOME=/home/kid", "-e", f"TZ={timezone()}", "-e", "CLAUDE_CODE_OAUTH_TOKEN",
            "-e", "DISABLE_AUTOUPDATER=1", "-e", "CLAUDE_CODE_DISABLE_NONESSENTIAL_TRAFFIC=1",
            "-w", "/home/kid", self.image,
            "claude", "-p", "--output-format", "stream-json", "--verbose",
            "--tools", "WebSearch", "--allowedTools", "WebSearch", "--strict-mcp-config", "--setting-sources", "",
            "--disable-slash-commands", "--no-session-persistence", "--system-prompt", turn.instructions,
            "--model", self.model, "--effort", "low", "--", text,
        ]

    def ask(self, turn):
        name = f"kiste-kids-{uuid.uuid4().hex[:12]}"

        def kill():   # ending `docker run` is not enough, the container would go on
            subprocess.run(["docker", "kill", name], capture_output=True, timeout=20)

        env = {**os.environ, "CLAUDE_CODE_OAUTH_TOKEN": self.token}
        with closing(_claude.run(self.command(turn, name), "/", self.timeout, self._usage, env, kill)) as events:
            for event in events:   # its session is gone together with the container
                yield Done() if isinstance(event, Done) else event


def create(settings):
    return ClaudeContainer(_claude.binary(settings), settings.str("claude_container.token"),
                           settings.str("claude_container.model", "claude-sonnet-5-6"),
                           settings.str("claude_container.image", "debian:trixie-slim"),
                           settings.int("claude_container.timeout", 90), _claude.usage_for(settings),
                           registry.language(settings))
