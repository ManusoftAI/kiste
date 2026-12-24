"""Run an agent program that prints one JSON event per line, and never leave it running. For brain adapters:

    with AgentProcess(cmd, folder, timeout) as agent:
        for event in agent:
            ...
            yield Say(...)
    agent.code, agent.stderr        # how it ended

Leaving the block early, also because the server closed your generator, kills the program with everything it started.
Out of time, it is killed and `agent.timed_out.is_set()`: raise BrainError("timeout") then.
"""
from __future__ import annotations

import json
import os
import signal
import subprocess
import tempfile
import threading
from typing import Callable, Iterator, Optional


class AgentProcess:
    def __init__(self, cmd: list[str], folder: str, timeout: float, env: Optional[dict] = None,
                 on_kill: Optional[Callable[[], None]] = None, text: Optional[str] = None):
        """`text` is its input, for what is too long for the command line. `on_kill` runs first when the program has to be stopped, e.g. to stop its container."""
        self.cmd, self.folder, self.timeout, self.env, self.on_kill, self.text = cmd, folder, timeout, env, on_kill, text
        self.timed_out = threading.Event()
        self.code: Optional[int] = None
        self.stderr = ""

    def __enter__(self) -> "AgentProcess":
        self._err = tempfile.TemporaryFile("w+")
        given = subprocess.DEVNULL
        try:
            if self.text is not None:
                given = tempfile.TemporaryFile("w+", encoding="utf-8")
                given.write(self.text)
                given.seek(0)
            self._proc = subprocess.Popen(self.cmd, cwd=self.folder, stdout=subprocess.PIPE, stderr=self._err, text=True,
                                          stdin=given, env=self.env, start_new_session=True)
        except BaseException:
            self._err.close()
            raise
        finally:
            if given is not subprocess.DEVNULL:
                given.close()   # the program has its own
        self._killer = threading.Timer(self.timeout, self._too_late)
        self._killer.start()
        return self

    def __iter__(self) -> Iterator[dict]:
        for line in self._proc.stdout:
            try:
                event = json.loads(line)
            except ValueError:
                continue
            if isinstance(event, dict):
                yield event
        self._proc.wait()

    def __exit__(self, kind, _error, _trace) -> None:
        try:
            if kind is not None:
                self.kill()
            self.code = self._proc.wait()
        finally:
            self._killer.cancel()
            self._proc.stdout.close()
            self._err.seek(0)
            self.stderr = self._err.read()
            self._err.close()

    def _too_late(self) -> None:
        self.timed_out.set()
        self.kill()

    def kill(self) -> None:
        try:
            if self.on_kill:
                self.on_kill()
        finally:   # with its running tools (grep, curl ...), they would keep the output open
            try:
                os.killpg(self._proc.pid, signal.SIGKILL)
            except (ProcessLookupError, PermissionError):
                self._proc.kill()
