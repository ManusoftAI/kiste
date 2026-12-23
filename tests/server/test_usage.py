"""Quota: shape of the answer, probe, broken storage."""
import json
import subprocess
import time
from types import SimpleNamespace

import pytest

from kiste.adapters.brain import _claude
from kiste.lang import de, en

INFO = {"unifiedWindows": {"seven_day": {"utilization": 0.5, "resetsAt": 2000000000, "status": "allowed"},
                           "neu_dabei": {"utilization": None},
                           "five_hour": {"utilization": 0.123456, "resetsAt": 1999999999, "status": "rejected"}}}
ENTERPRISE = {   # numbers from /usage on a company account, 2026-12-22; there are no periods
    "five_hour": None, "seven_day": None, "extra_usage": {"is_enabled": True, "decimal_places": 2, "spend_limit_reached": False},
    "spend": {"enabled": True, "percent": 63, "used": {"amount_minor": 19092, "currency": "USD", "exponent": 2},
              "limit": {"amount_minor": 30000, "currency": "USD", "exponent": 2}}}
SUBSCRIPTION = {
    "five_hour": {"utilization": 4, "utilization_precise": 3.5, "resets_at": "2026-12-22T21:20:00+00:00"},
    "seven_day": {"utilization": 82, "resets_at": "2026-12-25T07:00:00+00:00"}, "seven_day_opus": None,
    "spend": {"enabled": False, "used": {"amount_minor": 0, "currency": "USD", "exponent": 2}, "limit": None}}
EVENT = {"type": "rate_limit_event", "rate_limit_info": INFO}


def answer(limits):
    """What Claude Code writes when it is asked for get_usage."""
    return "\n".join(json.dumps({"type": "control_response", "response": {
        "subtype": "success", "request_id": name, "response": r}})
        for name, r in (("initialize", {"commands": []}), ("get_usage", {"rate_limits": limits})))


@pytest.fixture
def probe(monkeypatch):
    """Counts the probes; out = output or error."""
    p = SimpleNamespace(n=0, out="")

    def run(cmd, **_):
        p.n += 1
        if isinstance(p.out, Exception):
            raise p.out
        return SimpleNamespace(stdout=p.out)
    monkeypatch.setattr(subprocess, "run", run)
    return p


def make(tmp_path):
    return _claude.Usage("claude", tmp_path / "usage.json", de)


def test_snapshot_shape(tmp_path, probe):
    u = make(tmp_path)
    u.record(EVENT)
    s = u.snapshot()
    assert [(x["id"], x["label"], x["used"]) for x in s["limits"]] == [
        ("five_hour", "5 Stunden", 0.1235), ("seven_day", "Woche", 0.5), ("neu_dabei", "neu dabei", None)]
    assert s["limits"][0]["status"] == "rejected" and s["limits"][0]["window_s"] == 18000
    assert s["error"] is None and probe.n == 0
    assert make(tmp_path).snapshot()["limits"] == s["limits"], "survives a restart"


def test_old_event_format(tmp_path, probe):
    u = make(tmp_path)
    u.record({"type": "rate_limit_event", "rate_limit_info": {"rateLimitType": "five_hour", "utilization": 1}})
    assert u.snapshot()["limits"][0]["used"] == 1.0
    u.record({"type": "assistant"})
    u.record({"type": "rate_limit_event"})
    assert len(u.snapshot()["limits"]) == 1


@pytest.mark.parametrize("content", ["", "{", "[]", "null", "{}"])
def test_broken_file(tmp_path, probe, content):
    (tmp_path / "usage.json").write_text(content)
    probe.out = answer(SUBSCRIPTION)
    assert len(make(tmp_path).snapshot()["limits"]) == 2


@pytest.mark.parametrize("out", ["", "kein json", "[]", answer(None), answer({}), OSError("claude fehlt"), subprocess.TimeoutExpired("claude", 90)])
def test_failed_probe_is_not_repeated_at_once(tmp_path, probe, out):
    """Otherwise every request of the box waited up to 90 s for a new probe."""
    probe.out = out
    u = make(tmp_path)
    for _ in range(3):
        assert u.snapshot()["error"] and not u.snapshot()["limits"]
    assert probe.n == 1
    u._tried -= _claude.RETRY_S + 1
    probe.out = answer(SUBSCRIPTION)
    assert u.snapshot()["limits"] and probe.n == 2


def test_stale_values_are_shown_while_refreshing(tmp_path, probe):
    u = make(tmp_path)
    u.record(EVENT)
    u._updated -= 3600
    assert u.snapshot()["age_s"] >= 3600
    for _ in range(100):
        if not u._probing:
            break
        time.sleep(0.01)
    assert probe.n == 1


def test_brain_without_quotas(w):
    assert w.server.usage()["limits"] == [] and w.server.usage()["error"]


def test_subscription_is_asked_for(tmp_path, probe):
    probe.out = answer(SUBSCRIPTION)
    limits = make(tmp_path).snapshot()["limits"]
    assert [(x["id"], x["used"], x["resets_at"]) for x in limits] == [
        ("five_hour", 0.035, 1797974400), ("seven_day", 0.82, 1798182000)]
    assert not any("value" in x for x in limits)


def test_money_of_a_company_account(tmp_path, probe, monkeypatch):
    monkeypatch.setattr(_claude.time, "time", lambda: 1797957000)   # 2026-12-22
    probe.out = answer(ENTERPRISE)
    u = make(tmp_path)
    (x,) = u.snapshot()["limits"]
    assert (x["value"], x["of"], x["used"], x["status"]) == ("191 $", "von 300 $", 0.6364, "allowed")
    assert x["resets_at"] == 1798761600 and x["window_s"] == 31 * 86400   # 2027-01-01, as Claude Code says itself
    # Every run reports this, without an amount: must not wipe out what we know
    u.record({"type": "rate_limit_event", "rate_limit_info": {"status": "allowed", "rateLimitType": "overage"}})
    assert u.snapshot()["limits"] == [x] and make(tmp_path).snapshot()["limits"] == [x] and probe.n == 1


@pytest.mark.parametrize("change,used,of,status", [
    ({"limit": None}, None, "", "allowed"),
    ({"used": {"amount_minor": 30100, "currency": "USD", "exponent": 2}}, 1.0033, "von 300 $", "rejected"),
    ({"used": {"amount_minor": 1250, "currency": "EUR", "exponent": 2}}, 0.0417, "von 300 €", "allowed")])
def test_money_variants(tmp_path, probe, change, used, of, status):
    probe.out = answer({**ENTERPRISE, "spend": {**ENTERPRISE["spend"], **change}})
    (x,) = make(tmp_path).snapshot()["limits"]
    assert (x["used"], x["of"], x["status"]) == (used, of, status)


def test_old_report_without_amount_is_no_quota(tmp_path, probe):
    """Written by the version before: showed an empty ring."""
    (tmp_path / "usage.json").write_text(json.dumps({"info": {"rateLimitType": "overage"}, "updated": time.time()}))
    assert make(tmp_path).snapshot()["limits"] == []


def test_month():
    def day(t):
        return time.strftime("%Y-%m-%d", time.gmtime(t))
    for now, want in ((1797957000, ("2026-12-01", "2027-01-01")), (1801440000, ("2027-02-01", "2027-03-01"))):
        assert tuple(map(day, _claude.month(now))) == want


def test_amounts_are_short():
    assert [de.money(x, "USD") for x in (0, 12.4, 99.5, 190.92, 1500)] == ["0 $", "12,40 $", "99,50 $", "191 $", "1500 $"]
    assert en.money(12.4, "USD") == "$12.40" and en.money(12, "CHF") == "12 CHF" and en.of_limit("$300") == "of $300"


def test_a_warning_is_not_used_up(tmp_path, probe):
    """The box shows everything but "allowed" as used up."""
    u = make(tmp_path)
    u.record({"type": "rate_limit_event", "rate_limit_info": {"unifiedWindows": {
        "five_hour": {"utilization": 0.8, "status": "allowed_warning"}, "seven_day": {"utilization": 1, "status": "rejected"}}}})
    assert [x["status"] for x in u.snapshot()["limits"]] == ["allowed", "rejected"]
