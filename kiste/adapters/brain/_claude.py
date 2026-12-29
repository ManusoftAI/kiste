"""Shared by the two Claude Code adapters: run the program, read its event stream, remember the quotas."""
from __future__ import annotations

import json
import logging
import re
import subprocess
import tempfile
import threading
import time
from datetime import datetime, timezone
from pathlib import Path
from typing import Callable, Iterator, Optional

from kiste import registry
from kiste.agent_process import AgentProcess
from kiste.contracts import BrainError, Done, Event, FollowUps, Say, Working, usage_shape

log = logging.getLogger("kiste.claude")

LIMIT = re.compile(r"(usage|session|weekly|rate|hit your|reached your).{0,20}limit|limit reached|\b429\b", re.I)


def error(message: str) -> BrainError:
    if "No conversation found" in message:
        return BrainError("session_lost", message)
    return BrainError("limit" if LIMIT.search(message) else "failed", message)


def message(text: str) -> str:
    return json.dumps({"type": "user", "message": {"role": "user", "content": text}}) + "\n"


def run(cmd: list[str], cwd: str, timeout: float, usage: "Usage", env: Optional[dict] = None,
        on_kill: Optional[Callable[[], None]] = None, session: Optional[str] = None,
        text: str | Callable[[], tuple[str, float]] | None = None, follow_ups: Optional[FollowUps] = None) -> Iterator[Event]:
    """Run `claude -p --output-format stream-json`. Every text it writes, also before tool calls, is yielded as it
    arrives. `on_kill` runs first when the program has to be stopped.
    With `follow_ups`, `text` and what is said later go in as messages. Claude Code reads them between two steps of its work.
    A `text` that is not known yet also goes in as a message, with its own time: see `quick` in contracts.py."""
    texts: list[str] = []
    result = None
    later = text if callable(text) else None
    if follow_ups:
        text = message(text or "")
    with AgentProcess(cmd, cwd, timeout, env, on_kill, None if later else text, keep_open=bool(later or follow_ups)) as agent:
        if later:
            known, agent.timeout = later()
            try:
                agent.send(message(known))
            except (OSError, ValueError):   # it has ended already: its output says why
                pass
            agent.end_input()
        for ev in agent:
            if follow_ups and ev.get("type") == "system" and ev.get("subtype") == "init":   # not before: the session may be gone
                if result is None:
                    follow_ups.open(lambda said: agent.send(message(said)))
            elif follow_ups and ev.get("type") == "result":
                # What came at the last moment is still in its input: it answers that, too, with a result of its own, and ends
                follow_ups.close()
                agent.end_input()
            if ev.get("type") == "rate_limit_event":
                usage.record(ev)
            elif ev.get("type") == "assistant":
                for block in (ev.get("message") or {}).get("content") or []:
                    if block.get("type") == "text" and block.get("text", "").strip():
                        texts.append(block["text"].strip())
                        yield Say(block["text"])
                    elif block.get("type") == "tool_use":
                        yield Working(block.get("name") or "")
            elif ev.get("type") == "result":
                result = ev
    if result is None and agent.timed_out.is_set():
        raise BrainError("timeout")
    if result is None:
        raise error(f"Claude gave no result (exit {agent.code}): {agent.stderr[-500:]}")
    if result.get("is_error"):
        # errors at the start (session gone ...) are in `errors`, not in `result`
        why = result.get("result") or "; ".join(map(str, result.get("errors") or [])) or agent.stderr[-500:]
        raise error(f"Claude error: {str(why)[:500]}")
    final = (result.get("result") or "").strip()
    if final and final not in texts:   # normally the result is the last text block, already spoken
        yield Say(final)
    yield Done(result.get("session_id") or session)


# ------------------------------------------------------------------ quotas

RETRY_S = 300
WINDOWS = {   # in the order of the display
    "five_hour": 5 * 3600,
    "seven_day": 7 * 86400,
    "seven_day_opus": 7 * 86400,
    "seven_day_sonnet": 7 * 86400,
}


def ask_usage(claude_bin: str, timeout: float = 40) -> dict:
    """What /usage shows, as data: `rate_limits` of the control request get_usage. No model is asked, it costs nothing.
    Checked with Claude Code 2.1.355; raises ValueError if this version cannot do it."""
    cmd = [claude_bin, "-p", "--input-format", "stream-json", "--output-format", "stream-json", "--verbose",
           "--no-session-persistence", "--strict-mcp-config"]
    asks = "".join(json.dumps({"type": "control_request", "request_id": s, "request": {"subtype": s}}) + "\n"
                   for s in ("initialize", "get_usage"))
    out = subprocess.run(cmd, input=asks, capture_output=True, encoding="utf-8", timeout=timeout, cwd=tempfile.gettempdir()).stdout
    for line in out.splitlines():
        try:
            answer = json.loads(line).get("response") or {}
        except (ValueError, AttributeError):
            continue
        if answer.get("request_id") == "get_usage":
            limits = (answer.get("response") or {}).get("rate_limits")
            if isinstance(limits, dict):
                return limits
    raise ValueError("Claude Code does not answer get_usage")


def unix(text) -> Optional[int]:
    return int(datetime.fromisoformat(text).timestamp()) if text else None


def windows_of(limits: dict) -> dict:
    """The periods of a subscription, in the form of the rate_limit_event."""
    found = {}
    for key in WINDOWS:
        w = limits.get(key) or {}
        if w.get("utilization") is not None:
            used = w.get("utilization_precise", w["utilization"]) / 100
            found[key] = {"utilization": used, "resetsAt": unix(w.get("resets_at")),
                          "status": "rejected" if used >= 1 else "allowed"}
    return found


def spend_of(limits: dict) -> Optional[dict]:
    """Money: usage credits, for Enterprise with usage-based billing all there is. None = not switched on."""
    def amount(x) -> Optional[float]:
        return None if not x else x["amount_minor"] / 10 ** x.get("exponent", 2)
    spend = limits.get("spend") or {}
    used, limit = amount(spend.get("used")), amount(spend.get("limit"))
    if not spend.get("enabled") or used is None:
        return None
    extra = limits.get("extra_usage") or {}
    if limit is None and extra.get("monthly_limit"):
        limit = extra["monthly_limit"] / 10 ** (extra.get("decimal_places") or 2)
    return {"used": used, "limit": limit, "currency": spend["used"].get("currency") or "USD",
            "reached": bool(extra.get("spend_limit_reached"))}


def month(now: float) -> tuple[int, int]:
    """Start and end of the month, in UTC: that is when the credits start again."""
    d = datetime.fromtimestamp(now, timezone.utc)
    start = datetime(d.year, d.month, 1, tzinfo=timezone.utc)
    return int(start.timestamp()), int(datetime(d.year + d.month // 12, d.month % 12 + 1, 1, tzinfo=timezone.utc).timestamp())


class Usage:
    """Quotas for the display. Every run reports the periods of a subscription (`rate_limit_event`), the last one is kept.
    Money is not in there. For that, and when the last report is too old, Claude Code is asked (ask_usage)."""

    def __init__(self, claude_bin: str, state_file: Path, lang, max_age_s: int = 600, max_age_money_s: int = 120):
        self.claude_bin = claude_bin
        self.state_file = state_file
        self.lang = lang
        self.max_age_s, self.max_age_money_s = max_age_s, max_age_money_s
        self._lock = threading.Lock()
        self._probing = False
        self._tried = 0.0   # last question, also a failed one
        self._last: Optional[dict] = None    # the event, or in the same form what ask_usage found
        self._spend: Optional[dict] = None
        self._updated = 0.0
        self._error: Optional[str] = None
        try:
            saved = json.loads(state_file.read_text())
            self._last, self._updated, self._spend = saved["info"], saved["updated"], saved.get("spend")
        except (OSError, ValueError, KeyError, TypeError):
            pass

    def record(self, event: dict) -> None:
        if event.get("type") != "rate_limit_event":
            return
        info = event.get("rate_limit_info") or {}
        if info.get("rateLimitType") == "overage" and not info.get("unifiedWindows"):
            return   # paid with money, and the event does not say how much
        if not info.get("unifiedWindows") and not info.get("rateLimitType"):
            return
        self._keep(info, self._spend)

    def _keep(self, info: dict, spend: Optional[dict]) -> None:
        with self._lock:
            self._last, self._spend, self._updated, self._error = info, spend, time.time(), None
        try:
            tmp = self.state_file.with_suffix(".tmp")
            tmp.write_text(json.dumps({"info": info, "spend": spend, "updated": self._updated}))
            tmp.replace(self.state_file)
        except OSError as e:
            log.warning("usage state not saved: %s", e)

    def _probe(self) -> None:
        try:
            limits = ask_usage(self.claude_bin)
            windows, spend = windows_of(limits), spend_of(limits)
            if windows or spend:
                self._keep({"unifiedWindows": windows}, spend)
            else:
                self._error = self.lang.NO_QUOTA
        except Exception as e:  # noqa: BLE001 - the display must go on
            log.warning("usage not available: %s", e)
            self._error = f"{self.lang.NO_QUOTA}: {e}"[:200]
        finally:
            self._probing = False

    def snapshot(self, refresh: bool = False) -> dict:
        stale = time.time() - self._updated > (self.max_age_money_s if self._spend else self.max_age_s)
        # after a failed question, do not start the next one with every request of the box
        due = refresh or (stale and time.time() - self._tried > (self.max_age_money_s if self._spend else RETRY_S))
        with self._lock:
            start = due and not self._probing
            if start:
                self._probing, self._tried = True, time.time()
        if start:
            if self._last is None:
                self._probe()   # first time: wait, otherwise there is nothing to show
            else:
                threading.Thread(target=self._probe, daemon=True).start()
        with self._lock:
            info, spend, updated, err = self._last, self._spend, self._updated, self._error
        windows = (info or {}).get("unifiedWindows") or {}
        if not windows and (info or {}).get("rateLimitType", "overage") != "overage":
            windows = {info["rateLimitType"]: {"utilization": info.get("utilization"),
                                               "resetsAt": info.get("resetsAt"),
                                               "status": info.get("status")}}
        limits = []
        for key, w in windows.items():
            used = w.get("utilization")
            limits.append({
                "id": key,
                "label": self.lang.QUOTA_LABELS.get(key, key.replace("_", " ")),
                "used": None if used is None else round(float(used), 4),
                "resets_at": w.get("resetsAt"),
                "window_s": WINDOWS.get(key),
                "status": "allowed" if (w.get("status") or "allowed").startswith("allowed") else w["status"],   # "allowed_warning"
            })
        order = list(WINDOWS)
        limits.sort(key=lambda x: order.index(x["id"]) if x["id"] in order else len(order))
        if spend:
            limits.append(self._money(spend, updated))
        return usage_shape("anthropic", "Claude", "claude-code", limits, updated,
                           int(time.time() - updated) if updated else None, err)

    def _money(self, spend: dict, updated: float) -> dict:
        used, limit, (start, resets) = spend["used"], spend["limit"], month(updated)
        out = {"id": "spend", "label": self.lang.QUOTA_LABELS["spend"], "used": None, "resets_at": resets,
               "window_s": resets - start if limit else None, "status": "allowed",
               "value": self.lang.money(used, spend["currency"]), "of": ""}
        if limit:
            out |= {"used": round(used / limit, 4), "of": self.lang.of_limit(self.lang.money(limit, spend["currency"]))}
        if spend["reached"] or (limit and used >= limit):
            out["status"] = "rejected"
        return out


_usages: dict[Path, Usage] = {}


def binary(settings) -> str:
    return str(settings.path("claude_code.program", Path.home() / ".local/bin/claude"))


def usage_for(settings) -> Usage:
    """One per data folder: the owner's and the kids' runs draw on the same quota."""
    return _usages.setdefault(settings.data, Usage(binary(settings), settings.data / "usage.json", registry.language(settings)))
