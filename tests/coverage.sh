#!/usr/bin/env bash
# Which lines do the tests run? All parts together (~20 min), or only some; the others keep what was counted last:
#   tests/coverage.sh [server|box|page|client|android ...]     table, and a page with every line: ~/.cache/kiste/coverage/index.html
# android needs a running emulator (tests/android/run.sh) and is left out without one. The iPhone is counted on a Mac by client/ios/test.sh:
# with its build/coverage.json here, or IOS=<that file>, it is in the report too.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$HERE/.."
OUT="${XDG_CACHE_HOME:-$HOME/.cache}/kiste/coverage"
mkdir -p "$OUT"
cd "$ROOT"
RAW="$(mktemp -d)"
trap 'rm -r -- "$RAW"' EXIT
FAILED=0

server() {   # also what it starts itself, that is what the tests in flow are about
  printf '[run]\nbranch = True\nparallel = True\nsource = kiste,speaker,app,site,shortcut,install,client\npatch = subprocess\nsigterm = True\ndata_file = %s/data\n[report]\nexclude_also =\n  if __name__ == .__main__.:\n' "$RAW" > "$RAW/rc"
  COVERAGE_PROCESS_START="$RAW/rc" COVERAGE_RCFILE="$RAW/rc" PYTHONPATH="$ROOT" \
    uv run --with 'coverage>=7.10' python -m coverage run -m pytest -q -p no:cacheprovider -W ignore::DeprecationWarning tests/server tests/flow || return 1
  export COVERAGE_RCFILE="$RAW/rc"
  uv run --with 'coverage>=7.10' python -m coverage combine -q && uv run --with 'coverage>=7.10' python -m coverage lcov -q -o "$OUT/server.lcov"
}
box() { COVERAGE="$OUT" tests/box/run.sh; }
page() { COVERAGE="$RAW" tests/page/run.sh && python3 tests/coverage.py js "$RAW" "$OUT/page.lcov"; }
client() {
  COVERAGE="$RAW" tests/client/run.sh || return 1
  # The programs of `cargo test` and the app itself, which was looked at from outside
  docker run --rm -u "$(id -u):$(id -g)" -v "${XDG_CACHE_HOME:-$HOME/.cache}/kiste/client-test/counted:/target:ro" -v "$RAW:/cov" kiste-client-test bash -ec '
    tools=$(dirname "$(find / -name llvm-cov -path "*rustlib*" 2> /dev/null | head -1)")
    find /cov -name "*.profraw" -size +0 > /tmp/all
    "$tools/llvm-profdata" merge -sparse --failure-mode=all -f /tmp/all -o /tmp/merged 2> /dev/null
    objects=(/target/debug/kiste-desktop)
    while read -r one; do objects+=(-object "$one"); done < /target/tests
    "$tools/llvm-cov" export -format=lcov -instr-profile=/tmp/merged -ignore-filename-regex="(registry|rustc|/tests/|/examples/|/target/)" "${objects[@]}" 2> /dev/null > /cov/rust.lcov'
  sed -E 's#^SF:/tmp/(client|c)/#SF:client/#' "$RAW/rust.lcov" > "$OUT/client.lcov"
}
android() {
  COVERAGE="$RAW" tests/android/run.sh || return 1
  ls "$RAW"/*.ec > /dev/null 2>&1 || return 0   # no emulator
  local cli="$OUT/jacococli.jar" b=client/android/build/app
  [ -f "$cli" ] || curl -fsSL --retry 3 -o "$cli" https://repo1.maven.org/maven2/org/jacoco/org.jacoco.cli/0.8.13/org.jacoco.cli-0.8.13-nodeps.jar
  docker run --rm --entrypoint java -u "$(id -u):$(id -g)" -v "$RAW:/cov" -v "$cli:/cli.jar:ro" -v "$ROOT/$b/tmp/kotlin-classes/debug:/classes:ro" kiste-android \
    -jar /cli.jar report $(cd "$RAW" && ls ./*.ec | sed 's#^\./#/cov/#') --classfiles /classes --xml /cov/android.xml > /dev/null
  python3 tests/coverage.py jacoco "$RAW/android.xml" "$OUT/android.lcov"
}

for one in ${@:-server box page client android}; do
  case $one in server | box | page | client | android) ;; *) echo "server, box, page, client or android?" >&2; exit 2 ;; esac
  "$one" || { FAILED=1; echo "Some tests of $one FAILED, what they ran is not counted" >&2; }
  rm -rf "${RAW:?}"/*
done
ios="${IOS:-client/ios/build/coverage.json}"
[ ! -f "$ios" ] || python3 tests/coverage.py xccov "$ios" "$OUT/ios.lcov"
echo
python3 tests/coverage.py report "$OUT" "$OUT/index.html"
echo "$OUT/index.html"
exit $FAILED
