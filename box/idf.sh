#!/usr/bin/env bash
# Run ESP-IDF in a Docker container (no IDF needed on the host).
# Usage: box/idf.sh <idf.py arguments>, e.g. box/idf.sh build
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
mkdir -p "$HERE/.cache"
[ -d "$HERE/vendor/waveshare/examples" ] || "$HERE/fetch-vendor.sh"   # in a fresh clone
exec docker run --rm \
  --user "$(id -u):$(id -g)" \
  -e HOME=/cache -e IDF_COMPONENT_CACHE_PATH=/cache/components \
  -v "$HERE/.cache:/cache" \
  -v "$HERE:/box" -w /box/${FW_DIR:-firmware} \
  espressif/idf:${IDF_IMAGE:-v6.1} idf.py "$@"
