#!/usr/bin/env bash
# All tests before a release (~25 s). box/build.sh and release.sh call this.
#   tests/run.sh          without network and without real data
#   tests/run.sh --live   also against the running service and the real container of the kids mode (costs one question)
set -uo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
[ "${1:-}" = "--live" ] && export KISTE_LIVE_TEST=1
cd "$ROOT"
uv run --no-sync python -c "import pytest, fastapi" 2>/dev/null || uv sync --frozen || exit 1   # fresh clone, or installed without the test packages
OUT="$(mktemp)"
PAGE_OUT="$(mktemp)"
trap 'rm -f -- "$OUT" "$PAGE_OUT"' EXIT
tests/box/run.sh > "$OUT" 2>&1 &
BOX=$!
tests/page/run.sh > "$PAGE_OUT" 2>&1 &
PAGE=$!
uv run --no-sync python -m pytest -q -p no:cacheprovider -W ignore::DeprecationWarning tests/server tests/flow
SERVER=$?
wait $BOX
BOX=$?
wait $PAGE
PAGE=$?
cat "$PAGE_OUT"
if [ $BOX -eq 0 ]; then tail -1 "$OUT"; else cat "$OUT"; fi
if [ $SERVER -ne 0 ] || [ $BOX -ne 0 ] || [ $PAGE -ne 0 ]; then echo "TESTS FAILED" >&2; exit 1; fi
echo "All tests ok"
