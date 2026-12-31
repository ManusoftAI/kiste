#!/bin/bash
# As build.sh, with nothing installed but Docker. What was downloaded and built stays in ~/.cache/kiste/android
set -euo pipefail
cd "$(dirname "$0")"
docker build -q -t kiste-android - < Dockerfile > /dev/null
keep=$HOME/.cache/kiste/android
mkdir -p "$keep"/{home/android,cargo,target}
docker run --rm --cpus "${CPUS:-3}" --cpu-shares 128 -u "$(id -u):$(id -g)" -e HOME=/keep/home -e ANDROID_USER_HOME=/keep/home/android -e GRADLE_USER_HOME=/keep/home/gradle -e CARGO_TARGET_DIR=/keep/target \
  -e KISTE_BUILD -e KISTE_KEYSTORE -e KISTE_KEYSTORE_PASSWORD ${KISTE_KEYSTORE:+-v "$KISTE_KEYSTORE:$KISTE_KEYSTORE:ro"} \
  -v "$keep:/keep" -v "$keep/cargo:/opt/cargo/registry" -v "$(cd .. && pwd):/client" kiste-android /client/android/build.sh "$@"
