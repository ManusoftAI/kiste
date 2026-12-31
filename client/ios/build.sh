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
    xcodebuild "${args[@]}" -destination 'generic/platform=iOS' -allowProvisioningUpdates build
    phone=${KISTE_PHONE:-$(xcrun devicectl list devices --hide-headers --columns Identifier --filter "deviceProperties.name != '' AND connectionProperties.tunnelState != 'unavailable'" | awk 'NR==1{print $1}')}
    xcrun devicectl device install app --device "$phone" build/xcode/Build/Products/Release-iphoneos/Kiste.app ;;
esac
echo "client/ios/build/xcode/Build/Products/Release-$sdk/Kiste.app"
