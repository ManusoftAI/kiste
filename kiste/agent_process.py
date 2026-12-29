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

from .settings import WINDOWS


class AgentProcess:
    def __init__(self, cmd: list[str], folder: str, timeout: float, env: Optional[dict] = None,
                 on_kill: Optional[Callable[[], None]] = None, text: Optional[str] = None, keep_open: bool = False):
        """`text` is its input, for what is too long for the command line. `on_kill` runs first when the program has to be stopped, e.g. to stop its container.
        `keep_open`: more input follows with send(), until end_input()."""
        self.cmd, self.folder, self.timeout, self.env, self.on_kill, self.text = cmd, folder, timeout, env, on_kill, text
        self.keep_open = keep_open
        self.timed_out = threading.Event()
        self.code: Optional[int] = None
        self.stderr = ""

    def __enter__(self) -> "AgentProcess":
        self._err = tempfile.TemporaryFile("w+", encoding="utf-8", errors="replace")
        self._job = None
        given = subprocess.PIPE if self.keep_open else subprocess.DEVNULL
        try:
            if self.text is not None and not self.keep_open:
                given = tempfile.TemporaryFile("w+", encoding="utf-8")
                given.write(self.text)
                given.seek(0)
            self._proc = subprocess.Popen(self.cmd, cwd=self.folder, stdout=subprocess.PIPE, stderr=self._err, encoding="utf-8",
                                          errors="replace", stdin=given, env=self.env, start_new_session=not WINDOWS)
            if WINDOWS:
                from .windows import Job
                self._job = Job()
                self._job.add(self._proc)
        except BaseException:
            self._err.close()
            raise
        finally:
            if not isinstance(given, int):
                given.close()   # the program has its own
        self._start_clock()
        if self.keep_open and self.text is not None:
            try:
                self._write(self.text)
            except OSError:   # it has ended already: its output says why
                pass
        return self

    def _start_clock(self) -> None:
        self._killer = threading.Timer(self.timeout, self._too_late)
        self._killer.start()

    def _write(self, text: str) -> None:
        self._proc.stdin.write(text)
        self._proc.stdin.flush()

    def send(self, text: str) -> None:
        """More to do, from any thread, but not at the same time as end_input(). The time starts again. OSError or ValueError =
        the program does not listen any more."""
        self._write(text)
        self._killer.cancel()
        self._start_clock()

    def end_input(self) -> None:
        try:
            self._proc.stdin.close()
        except OSError:   # something was still on its way
            pass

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
            if self.keep_open:
                self.end_input()
            self.code = self._proc.wait()
        finally:
            self._killer.cancel()
            self._proc.stdout.close()
            self._err.seek(0)
            self.stderr = self._err.read()
            self._err.close()
            if self._job:
                self._job.close()

    def _too_late(self) -> None:
        self.timed_out.set()
        self.kill()

    def kill(self) -> None:
        try:
            if self.on_kill:
                self.on_kill()
        finally:   # with its running tools (grep, curl ...), they would keep the output open
            try:
                if self._job:
                    self._job.kill()
                else:
                    os.killpg(self._proc.pid, signal.SIGKILL)
            except (ProcessLookupError, PermissionError):
                self._proc.kill()
