#!/usr/bin/env bash
# Gets Waveshare's repository (Brookesia core, factory firmware as a model) into box/vendor, fixed to one commit.
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
COMMIT="dd4f388ac2744fe4abb0f7df08d87c35c09f3bf2"
[ -d "$HERE/vendor/waveshare/.git" ] || git clone https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-2.16.git "$HERE/vendor/waveshare"
git -C "$HERE/vendor/waveshare" fetch -q origin
git -C "$HERE/vendor/waveshare" checkout -q "$COMMIT"
