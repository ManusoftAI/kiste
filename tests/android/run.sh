#!/usr/bin/env bash
# The app for Android in an emulator (Android 14 or newer), against a server inside the tests: client/android/app/src/androidTest.
#   ADB="adb -s emulator-5554" tests/android/run.sh [class]    BeginTest, AppTest, PartsTest; needs Docker to build
# What the app had stored on that phone is gone afterwards. COVERAGE=<folder>: also counts which lines have run, see tests/coverage.sh
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
A="$ROOT/client/android"
APP=io.github.manusoftai.kiste
read -ra ADB <<< "${ADB:-adb}"
on() { "${ADB[@]}" shell "$@" < /dev/null; }
[ -n "$(on getprop sys.boot_completed 2> /dev/null)" ] || { echo "The app for Android: skipped (no emulator)"; exit 0; }
[ -n "${BUILT:-}" ] || "$A/docker.sh" test
on am force-stop $APP
for one in test tests; do
  "${ADB[@]}" shell "cat > /data/local/tmp/$one.apk" < "$A/build/out/kiste-$one.apk"
  on pm install -r -t /data/local/tmp/$one.apk > /dev/null
done
OUT="$(mktemp -d)"
trap 'rm -r -- "$OUT"' EXIT
FAILED=0
for class in ${1:-BeginTest AppTest PartsTest}; do
  on input keyevent KEYCODE_HOME   # an emulator does not like a program to end while it is shown
  sleep 3
  [ $class != BeginTest ] || on pm clear $APP > /dev/null
  # The program ends with its window, so the window has to stay until everything was written down
  on am instrument -w -e waitForActivitiesToComplete false -e class $APP.$class -e coverage true -e coverageFile /data/data/$APP/files/$class.ec $APP.test/androidx.test.runner.AndroidJUnitRunner | tee "$OUT/$class.txt" |
    grep -E "^(Error in|[0-9]+\) |java\.|OK |Tests run|FAILURES|.*AssertionError|.*Process crashed|INSTRUMENTATION_)|(Begin|App|Parts)Test\.kt" || true
  grep -q "^OK (" "$OUT/$class.txt" || FAILED=1
  [ -z "${COVERAGE:-}" ] || "${ADB[@]}" exec-out run-as $APP cat files/$class.ec < /dev/null > "$COVERAGE/$class.ec"
done
[ $FAILED -eq 0 ] && echo "App for Android: ok"
exit $FAILED
