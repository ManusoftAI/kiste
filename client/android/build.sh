#!/bin/bash
# Builds the app for Android with its widget. Needs the Android SDK with NDK, Java 17, Gradle and Rust with the targets below, or only Docker: docker.sh
#   client/android/build.sh            for a phone
#   client/android/build.sh emulator   for the emulator of a PC
#   client/android/build.sh test       for the emulator, with the tests of app/src/androidTest: tests/android/run.sh
# KISTE_KEYSTORE and KISTE_KEYSTORE_PASSWORD sign it with a key of your own, called "kiste".
set -euo pipefail
cd "$(dirname "$0")"
case ${1:-phone} in
  phone) targets=(aarch64-linux-android:arm64-v8a) ;;
  emulator | test) targets=(x86_64-linux-android:x86_64) ;;
  *) echo "phone, emulator or test?" >&2; exit 2 ;;
esac
package=io.github.manusoftai.kiste
export KISTE_VERSION=$(sed -n 's/^version = "\(.*\)"/\1/p' ../Cargo.toml | head -1) KISTE_BUILD=${KISTE_BUILD:-$(($(date +%s) / 600))}
export KISTE_TAURI=$(dirname "$(cargo metadata --format-version 1 --filter-platform aarch64-linux-android | python3 -c 'import json, sys; print(next(p["manifest_path"] for p in json.load(sys.stdin)["packages"] if p["name"] == "tauri"))')")/mobile/android
# Tauri writes the Kotlin side of its window here
main=$PWD/app/src/main
export WRY_ANDROID_PACKAGE=$package WRY_ANDROID_LIBRARY=kiste_app WRY_ANDROID_KOTLIN_FILES_OUT_DIR=$main/java/${package//.//}/generated
rm -rf "$main/jniLibs"
mkdir -p "$WRY_ANDROID_KOTLIN_FILES_OUT_DIR" build/assets
cp ../desktop/ui/designs.js build/assets/
tools=$(echo "${ANDROID_NDK_HOME:-$(ls -d "$ANDROID_HOME"/ndk/* | tail -1)}"/toolchains/llvm/prebuilt/*/bin)
for one in "${targets[@]}"; do
  target=${one%:*} abi=${one#*:}
  name=${target//-/_}
  export "CC_$name=$tools/${target}31-clang" "CXX_$name=$tools/${target}31-clang++" "AR_$name=$tools/llvm-ar" "CARGO_TARGET_${name^^}_LINKER=$tools/${target}31-clang"
  export "CARGO_TARGET_${name^^}_RUSTFLAGS=-Clink-arg=-Wl,-z,max-page-size=16384 -Clink-arg=-Wl,-soname,libkiste_app.so"
  (cd .. && cargo rustc --target "$target" --release -p kiste-desktop --lib --crate-type cdylib --features tauri/custom-protocol)
  mkdir -p "$main/jniLibs/$abi"
  "$tools/llvm-strip" -o "$main/jniLibs/$abi/libkiste_app.so" "${CARGO_TARGET_DIR:-../target}/$target/release/libkiste_app.so"
done
mkdir -p build/out
if [ "${1:-}" = test ]; then
  gradle --console=plain -q :app:assembleDebug :app:assembleDebugAndroidTest
  cp build/app/outputs/apk/debug/app-debug.apk build/out/kiste-test.apk
  cp build/app/outputs/apk/androidTest/debug/app-debug-androidTest.apk build/out/kiste-tests.apk
  exit
fi
gradle --console=plain -q :app:assembleRelease
cp build/app/outputs/apk/release/app-release.apk "build/out/kiste-${1:-phone}.apk"
echo "client/android/build/out/kiste-${1:-phone}.apk"
