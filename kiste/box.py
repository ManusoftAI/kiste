"""Housekeeping for the box itself: firmware updates, battery and radio history, its log, and a ping watch."""
from __future__ import annotations

import json
import re
import subprocess
import sys
import time
from datetime import datetime, timezone
from pathlib import Path

from .settings import timezone_rule

LOG_KEEP_DAYS = 14
PING_WAIT = "1000" if sys.platform == "darwin" else "1"   # one second: macOS counts in ms
_BUSY = "Failed to acquire LVGL lock"   # normal while the display draws, up to ten a second: only their number is kept


def clean(value: str) -> str:
    return re.sub(r"[^\w.-]", "", value)[:24]


class Box:
    def __init__(self, data: Path, dist: Path, ap_names: dict[str, str]):
        self.data, self.dist, self.ap_names = data, dist, ap_names
        self.state_file = data / "box.json"               # last reported version and address
        self.battery_log = data / "box-battery.csv"
        self.log_dir = data / "box-log"                   # survives switching the box off, unlike its own memory
        self._log_end: dict[str, int] = {}                # boot -> how far its log has arrived
        self._seen = {"ip": "", "t": 0.0}                 # last status report, for the ping watch

    def manifest(self, version: str, ip: str, reset: str) -> dict:
        """Update check: remembers who asked. Without a firmware there is only the time zone for its clock."""
        seen = {"version": version, "ip": ip, "seen": datetime.now(timezone.utc).isoformat(timespec="seconds"),
                "reset": reset}   # why it restarted; panic, int_wdt ... = crash
        tmp = self.state_file.with_suffix(".tmp")
        tmp.write_text(json.dumps(seen))
        tmp.replace(self.state_file)
        try:
            manifest = json.loads((self.dist / "manifest.json").read_text())
        except FileNotFoundError:
            manifest = {}
        rule = timezone_rule()
        return {**manifest, "tz": rule} if rule else manifest

    def status(self, ip: str, bat: int, mv: int, charging: int, screen: str, state: str, rssi: int, uptime: int,
               version: str, icc: int, bssid: str, ch: int) -> None:
        """Once a minute; gaps in the history = deep sleep."""
        if ip:
            self._seen.update(ip=ip, t=time.monotonic())
        new = not self.battery_log.exists()
        bssid = re.sub(r"[^0-9a-f]", "", bssid.lower())[:12]
        now = datetime.now(timezone.utc).isoformat(timespec="seconds")
        with self.battery_log.open("a") as f:
            if new:
                f.write("time,bat,mv,charging,screen,state,rssi,uptime,version,bssid,ch,ap\n")
            f.write(f"{now},{bat},{mv},{charging},{clean(screen)},{clean(state)},{rssi},{uptime},{clean(version)},"
                    f"{bssid},{ch},{self.ap_names.get(bssid, '')}\n")
        if icc >= 0:   # charging current (mA) set in the charger chip, only the latest
            (self.data / "box-charger.json").write_text(
                json.dumps({"time": now, "icc_ma": icc, "version": clean(version)}))

    def log(self, body: bytes, boot: str, pos: int, uptime: int, version: str) -> bool:
        """New log lines, once a minute, into box-log/YYYY-MM-DD.log (local time). False = we had them already: the
        box sends a piece again when our answer got lost."""
        key = re.sub(r"[^\w]", "", boot)[:16]
        if pos + len(body) <= self._log_end.get(key, -1):
            return False
        self._log_end[key] = pos + len(body)
        text = body.decode("utf-8", "replace").splitlines()
        lines = [x for x in text if x.strip() and _BUSY not in x]
        if busy := sum(_BUSY in x for x in text):   # many in a short time: something holds on to the display
            lines.append(f"(display busy: {busy} times)")
        now = datetime.now().astimezone()
        self.log_dir.mkdir(parents=True, exist_ok=True)
        path = self.log_dir / f"{now:%Y-%m-%d}.log"
        fresh = not path.exists()
        with path.open("a", encoding="utf-8") as f:
            f.write(f"=== {now:%H:%M:%S} boot={clean(boot)} pos={pos} uptime={uptime} version={clean(version)}\n")
            if lines:
                f.write("\n".join(lines) + "\n")
        if fresh:   # once a day, clear away old files
            cutoff = time.time() - LOG_KEEP_DAYS * 86400
            for old in self.log_dir.glob("*.log"):
                if old.stat().st_mtime < cutoff:
                    old.unlink(missing_ok=True)
        return True

    def ping_loop(self) -> None:
        """While the box is awake (status within 90 s), ping it every 2 s. box-log/ping-YYYY-MM-DD.log gets a line per
        minute and every gap with start and length, to tell later: radio gone, or only TCP or the server slow."""
        minute, sent, lost, rtts, gap_start = "", 0, 0, [], None
        def write(line: str) -> None:
            now = datetime.now().astimezone()
            self.log_dir.mkdir(parents=True, exist_ok=True)
            with (self.log_dir / f"ping-{now:%Y-%m-%d}.log").open("a", encoding="utf-8") as f:
                f.write(f"{now:%H:%M:%S} {line}\n")
        def flush() -> None:
            if sent:
                rtts.sort()
                med = rtts[len(rtts) // 2] if rtts else -1
                write(f"{minute} sent={sent} lost={lost} rtt_median={med:.0f}ms rtt_max={max(rtts, default=-1):.0f}ms")
        while True:
            ip, seen = self._seen["ip"], self._seen["t"]
            if not ip or time.monotonic() - seen > 90:
                if gap_start is not None:   # the box is probably falling asleep (up to 90 s after its last report)
                    write(f"gap until the end ({time.monotonic() - gap_start:.0f} s, the box may be in deep sleep)")
                    gap_start = None
                flush(); minute, sent, lost, rtts = "", 0, 0, []
                time.sleep(5)
                continue
            cur = datetime.now().astimezone().strftime("%H:%M")
            if cur != minute:
                flush(); minute, sent, lost, rtts = cur, 0, 0, []
            t0 = time.monotonic()
            try:
                r = subprocess.run(["ping", "-n", "-c1", "-W", PING_WAIT, ip], capture_output=True, text=True, timeout=3)
                m = re.search(r"time=([\d.]+) ms", r.stdout)
            except (OSError, subprocess.TimeoutExpired):
                m = None
            sent += 1
            if m:
                rtts.append(float(m.group(1)))
                if gap_start is not None:
                    write(f"gap over after {time.monotonic() - gap_start:.0f} s")
                    gap_start = None
            else:
                lost += 1
                if gap_start is None:
                    gap_start = t0
                    write(f"gap begins ({ip})")
            time.sleep(max(0.0, 2 - (time.monotonic() - t0)))
