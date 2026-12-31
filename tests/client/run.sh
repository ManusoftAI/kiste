#!/usr/bin/env bash
# The app for the computer: `cargo test`, then the real app in its window against a real server (~4 min, the first time 15).
# With a screen, a microphone and a speaker of its own in a container, so nobody sees or hears it. Needs Docker, otherwise it is skipped.
#   tests/client/run.sh              all
#   tests/client/run.sh -k meeting   only these of the real app
# COVERAGE=<folder>: also counts which lines have run, see tests/coverage.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/../.."
IMAGE=kiste-client-test
command -v docker > /dev/null || { echo "The app in its window: skipped (no Docker)"; exit 0; }
docker build -q -t "$IMAGE" "$HERE" > /dev/null
CACHE="${XDG_CACHE_HOME:-$HOME/.cache}/kiste/client-test"
KIND=plain FLAGS="" PROFILE=""
if [ -n "${COVERAGE:-}" ]; then
  KIND=counted FLAGS="-Cinstrument-coverage -Cllvm-args=-runtime-counter-relocation" PROFILE="/cov/unit-%m-%p.profraw"
  mkdir -p "$COVERAGE"
  export KISTE_TEST_COVERAGE="$COVERAGE"
fi
mkdir -p "$CACHE/$KIND" "$CACHE/cargo"
# As the user of this computer, or nobody could tidy up afterwards. The sources stay as they are: Tauri writes beside them
docker run --rm --init -u "$(id -u):$(id -g)" -v "$ROOT/client:/src:ro" -v "$CACHE/cargo:/cargo" -v "$CACHE/$KIND:/target" -v "${COVERAGE:-$CACHE}:/cov" \
  -e HOME=/tmp -e CARGO_HOME=/cargo -e CARGO_TARGET_DIR=/target -e CARGO_INCREMENTAL=0 -e RUSTFLAGS="$FLAGS" -e LLVM_PROFILE_FILE="$PROFILE" -e ONLY_APP="${1:+1}" "$IMAGE" bash -ec '
  mkdir /tmp/client && tar -C /src --exclude=./target --exclude=./android --exclude=./ios -cf - . | tar -C /tmp/client -xf - && cd /tmp/client
  [ -n "$ONLY_APP" ] || cargo test --locked -q -p kiste-core -p kiste-desktop --message-format=json 2> /tmp/said > /tmp/built || { cat /tmp/said; grep -v "^{" /tmp/built; exit 1; }
  [ -n "$ONLY_APP" ] || { grep -h "^test result: .* [1-9][0-9]* passed" /tmp/built; grep -o "\"executable\":\"[^\"]*" /tmp/built | cut -d\" -f4 | sort -u > /target/tests; }
  LLVM_PROFILE_FILE=/dev/null cargo build --locked -q -p kiste-desktop --features tauri/custom-protocol'
cd "$ROOT"
KISTE_TEST_APP="$CACHE/$KIND/debug/kiste-desktop" uv run --no-sync python -m pytest -q -p no:cacheprovider -W ignore::DeprecationWarning tests/client "$@"
