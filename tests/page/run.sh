#!/usr/bin/env bash
# Click through the setup page in a real browser (~10 s), behind it the real C code of the box. Then through the page for the iPhone, the window of the app and the website.
# Needs Docker with the Playwright image, otherwise the test is skipped. The npm package goes to ~/.cache once.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
C="$HERE/../../box/firmware/components"
CJSON="$HERE/../../box/firmware/managed_components/espressif__cjson/cJSON"
VERSION=1.46.1
IMAGE="mcr.microsoft.com/playwright:v$VERSION-jammy"
if ! docker image inspect "$IMAGE" > /dev/null 2>&1; then
  echo "Setup page in the browser: skipped (docker pull $IMAGE)"; exit 0
fi
CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/kiste-page-test-$VERSION"
# COVERAGE=<folder>: also counts which lines of the scripts have run, see tests/coverage.sh
in_docker() { docker run --rm --network host ${COVERAGE:+-e COVERAGE=/cov -v "$COVERAGE:/cov"} -v "$HERE/counted.mjs:/work/counted.mjs:ro" -u "$(id -u):$(id -g)" -e HOME=/tmp -e PLAYWRIGHT_BROWSERS_PATH=/ms-playwright "$@"; }
if [ ! -d "$CACHE/node_modules/playwright" ]; then
  mkdir -p "$CACHE"
  docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$CACHE:/work" -w /work -e PLAYWRIGHT_SKIP_BROWSER_DOWNLOAD=1 "$IMAGE" npm install --no-audit --no-fund "playwright@$VERSION" > /dev/null
fi
OUT="$(mktemp -d)"
SERVER=
trap '[ -z "$SERVER" ] || kill "$SERVER" 2>/dev/null || true; rm -r -- "$OUT"' EXIT
gcc -std=gnu17 -g -w -fsanitize=address,undefined -D_GNU_SOURCE -DRQ_ROOT='"x"' -DSDLOG_ROOT='"x"' -DBOX_STATUS_REPORT=0 \
  -I"$HERE/../box/stubs" -I"$HERE/../box" -I"$CJSON" -I"$C/box_config/include" -I"$C/UsageApp" -I"$C/../main" \
  -o "$OUT/page" "$HERE/page.c" "$CJSON/cJSON.c" -lm
export ASAN_OPTIONS=detect_leaks=0
python3 "$HERE/server.py" "$OUT/page" "$C/box_service/setup.html" > "$OUT/port" &
SERVER=$!
for _ in $(seq 50); do [ -s "$OUT/port" ] && break; sleep 0.1; done
python3 "$HERE/../../site/build.py" "$OUT/site"
# All at once
in_docker -e PORT="$(cat "$OUT/port")" -v "$HERE/page.mjs:/work/page.mjs:ro" -v "$CACHE/node_modules:/work/node_modules:ro" -w /work \
  "$IMAGE" timeout 60 node page.mjs & RUNS=($!)
in_docker ${SHOT:+-e SHOT=/shot -v "$SHOT:/shot"} -v "$HERE/phone.mjs:/work/phone.mjs:ro" -v "$HERE/../../kiste/phone.html:/work/phone.html:ro" \
  -v "$CACHE/node_modules:/work/node_modules:ro" -w /work "$IMAGE" timeout 60 node phone.mjs & RUNS+=($!)
in_docker ${SHOT:+-e SHOT=/shot -v "$SHOT:/shot"} -v "$HERE/client.mjs:/work/client.mjs:ro" -v "$HERE/../../client/desktop/ui:/ui:ro" \
  -v "$CACHE/node_modules:/work/node_modules:ro" -w /work "$IMAGE" timeout 120 node client.mjs & RUNS+=($!)
in_docker -v "$HERE/site.mjs:/work/site.mjs:ro" -v "$OUT/site:/site:ro" -v "$CACHE/node_modules:/work/node_modules:ro" -w /work "$IMAGE" timeout 60 node site.mjs & RUNS+=($!)
FAILED=0
for run in "${RUNS[@]}"; do wait "$run" || FAILED=1; done
exit $FAILED
