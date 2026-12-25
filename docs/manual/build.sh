#!/usr/bin/env bash
# The short manual as PDF, one for every language: docs/manual/build.sh [folder], otherwise ~/.cache/kiste/manual
# Texts: lang/<code>.json. Pictures: the screens from tests/view/view.sh and tests/view/film.sh --stills, with KISTE_LANG for the
# language. The notes in <code>-brain.jpg are invented, keep it that way. Needs Docker with the Playwright image, see tests/page/run.sh.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
VERSION=1.46.1
CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/kiste-page-test-$VERSION"
[ -d "$CACHE/node_modules/playwright" ] || { echo "Run tests/page/run.sh once, it loads Playwright" >&2; exit 1; }
TO="${1:-${KISTE_CACHE:-$HOME/.cache/kiste}/manual}"; mkdir -p "$TO"; TO="$(cd "$TO" && pwd)"
OUT="$(mktemp -d)"; trap 'rm -r -- "$OUT"' EXIT
python3 "$HERE/manual.py" "$OUT"
docker run --rm --network none -u "$(id -u):$(id -g)" -e HOME=/tmp -e PLAYWRIGHT_BROWSERS_PATH=/ms-playwright -v "$OUT:/out" -v "$HERE:$HERE:ro" \
  -v "$HERE/print.mjs:/work/print.mjs:ro" -v "$CACHE/node_modules:/work/node_modules:ro" -w /work "mcr.microsoft.com/playwright:v$VERSION-jammy" timeout 60 node print.mjs
cp "$OUT"/*.pdf "$TO/"
echo "$TO"
