#!/bin/bash
# Builds the app for the iPhone with its widget, on a Mac with Xcode, Rust and XcodeGen:
#   client/ios/build.sh sim      for the simulator, needs no account
#   client/ios/build.sh check    for an iPhone, but not signed: only to see that it builds
#   KISTE_TEAM=… client/ios/build.sh phone      signed, and put onto the connected iPhone. The team is shown in Xcode, Settings, Accounts
# With a team that does not own io.github.manusoftai.kiste, KISTE_ID=… gives it another name.
set -euo pipefail
cd "$(dirname "$0")"
what=${1:-sim}
export KISTE_TEAM=${KISTE_TEAM:-} KISTE_ID=${KISTE_ID:-io.github.manusoftai.kiste}
export KISTE_VERSION=$(sed -n 's/^version = "\(.*\)"/\1/p' ../Cargo.toml | head -1) KISTE_BUILD=${KISTE_BUILD:-$(date +%Y%m%d%H%M)}
export IPHONEOS_DEPLOYMENT_TARGET=26.0
case $what in
  sim) target=aarch64-apple-ios-sim sdk=iphonesimulator profile=dev from=debug ;;
  phone | check) target=aarch64-apple-ios sdk=iphoneos profile=release from=release ;;
  *) echo "sim, check or phone?" >&2; exit 2 ;;
esac

(cd .. && cargo rustc --target $target --profile $profile -p kiste-desktop --lib --crate-type staticlib --features tauri/custom-protocol)
mkdir -p build/$sdk
cp -c ../target/$target/$from/libkiste_app.a build/$sdk/ 2>/dev/null || cp ../target/$target/$from/libkiste_app.a build/$sdk/
"${XCODEGEN:-xcodegen}" --quiet

args=(-project Kiste.xcodeproj -scheme Kiste -configuration Release -derivedDataPath build/xcode -quiet)
case $what in
  sim) xcodebuild "${args[@]}" -sdk $sdk -destination 'generic/platform=iOS Simulator' ARCHS=arm64 CODE_SIGN_IDENTITY=- build ;;
  check) xcodebuild "${args[@]}" -sdk $sdk CODE_SIGNING_ALLOWED=NO build ;;
  phone)
    [ -n "$KISTE_TEAM" ] || { echo "KISTE_TEAM is missing" >&2; exit 2; }
    # Not one of the simulators, they are in the same list
    list=$(mktemp); trap 'rm -f "$list"' EXIT
    xcrun devicectl list devices --json-output "$list" >/dev/null
    phone=${KISTE_PHONE:-$(python3 -c 'import json, sys
print(next((h["udid"] for d in json.load(open(sys.argv[1]))["result"]["devices"] for h in [d["hardwareProperties"]]
            if h.get("reality") != "simulated" and h.get("platform") == "iOS" and d["connectionProperties"].get("tunnelState") != "unavailable"), ""))' "$list")}
    [ -n "$phone" ] || { echo "no iPhone is connected" >&2; exit 1; }
    # For this phone and not for any: a free account gets its permission only for a phone it knows
    xcodebuild "${args[@]}" -destination "platform=iOS,id=$phone" -allowProvisioningUpdates -allowProvisioningDeviceRegistration build
    xcrun devicectl device install app --device "$phone" build/xcode/Build/Products/Release-iphoneos/Kiste.app ;;
esac
echo "client/ios/build/xcode/Build/Products/Release-$sdk/Kiste.app"
