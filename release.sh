#!/usr/bin/env bash
# Deliver everything: tests, restart the server, then build the firmware and nudge the box.
#   ./release.sh          Server + Firmware
#   ./release.sh server   only the server
set -euo pipefail
cd "$(dirname "$0")"
tests/run.sh
systemctl --user restart "${KISTE_SERVICE:-kiste-server.service}"   # first of all: new firmware may expect new answers from the server
for _ in $(seq 30); do curl -fsS -m 2 http://127.0.0.1:10041/health >/dev/null 2>&1 && break; sleep 1; done
curl -fsS -m 2 http://127.0.0.1:10041/health; echo
[ "${1:-}" = "server" ] || SKIP_TESTS=1 box/build.sh push
