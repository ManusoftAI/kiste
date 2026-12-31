#!/bin/bash
# Tests the app in the simulator of a Mac that is running, connected to Units/server.py:
#   client/ios/test.sh                     its parts and what its buttons do (Units), then with a real finger on the Home Screen (Tests)
#   client/ios/test.sh KisteUnits/LiveTest only these
# The widgets have to be on the Home Screen: client/ios/test.sh KisteTests/Tour/testAddWidgets, once. Which lines have run: build/coverage.json
set -euo pipefail
cd "$(dirname "$0")"
id=io.github.manusoftai.kiste phone=${KISTE_SIMULATOR:-$(xcrun simctl list devices booted | sed -n 's/.*(\([0-9A-F-]\{36\}\)) (Booted).*/\1/p' | head -1)}
[ -n "$phone" ] || { echo "no simulator is running" >&2; exit 2; }
./build.sh sim > /dev/null
export KISTE_TEAM= KISTE_ID=$id KISTE_VERSION=0 KISTE_BUILD=1 IPHONEOS_DEPLOYMENT_TARGET=26.0
args=(-project Kiste.xcodeproj -scheme Kiste -configuration Release -derivedDataPath build/xcode -quiet -destination "id=$phone" ARCHS=arm64 CODE_SIGN_IDENTITY=- ENABLE_TESTABILITY=YES SWIFT_OPTIMIZATION_LEVEL=-Onone)
xcodebuild build-for-testing "${args[@]}" -enableCodeCoverage YES
xcrun simctl install "$phone" build/xcode/Build/Products/Release-iphonesimulator/Kiste.app
xcrun simctl privacy "$phone" grant microphone $id
python3 Units/server.py 8798 > build/server.log 2>&1 & server=$!
trap 'kill $server' EXIT
# Connected to the server of the tests; what was there before comes back afterwards. The folder moves with every installation
folder() { echo "$(xcrun simctl get_app_container "$phone" $id data)/Library/Application Support/$id"; }
mkdir -p "$(folder)"
[ -f build/settings.before ] || cp "$(folder)/settings.json" build/settings.before 2> /dev/null || true
trap 'kill $server; [ ! -f build/settings.before ] || mv build/settings.before "$(folder)/settings.json"' EXIT
cat > "$(folder)/settings.json" <<'S'
{"servers": [{"name": "", "place": "home", "link": {"url": "http://127.0.0.1:8798", "token": "test"}}, {"name": "", "place": "work", "link": {"url": "http://localhost:8798", "token": "test"}}]}
S
only=()
for one in "${@:-KisteUnits KisteTests/Tour/testAsk KisteTests/Tour/testRest KisteTests/Tour/testLink KisteTests/Tour/testDesigns}"; do for name in $one; do only+=("-only-testing:$name"); done; done
rm -rf build/tests.xcresult
failed=0
xcodebuild test-without-building "${args[@]}" -enableCodeCoverage YES -resultBundlePath build/tests.xcresult "${only[@]}" > build/tests.log 2>&1 || failed=1
grep -E "error:|Test Case.*(passed|failed)|\*\* " build/tests.log | cut -c1-300 || true
xcrun xccov view --archive --json build/tests.xcresult > build/coverage.json
[ $failed = 0 ] && echo "App for the iPhone: ok"
exit $failed
