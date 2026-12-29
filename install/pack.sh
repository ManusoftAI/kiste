#!/bin/bash
# Packs the server without tests and anything private, for a computer without Git: ./install/pack.sh <file.tgz>
# With the firmware from install/release.sh as second file, `kiste box` works there without a download.
set -euo pipefail
OUT="$(realpath "${1:?target file}")"
FIRMWARE="${2:+$(realpath "$2")}"
cd "$(dirname "$0")/.."
FILES=(app.py speaker.py voice-resume install.sh install.ps1 install kiste shortcut config.example docs client/README.md pyproject.toml uv.lock
       README.md AGENTS.md CLAUDE.md CONTRIBUTING.md SECURITY.md LICENSE NOTICE.md COMMERCIAL.md CLA.md)
[ -z "$(git status --porcelain -- "${FILES[@]}")" ] || { echo "commit first" >&2; exit 1; }
MORE=()
if [ -n "$FIRMWARE" ]; then
  [ "$(basename "$FIRMWARE")" = kiste-firmware.tar.gz ] || { echo "only the firmware from install/release.sh: it holds nothing of yours" >&2; exit 1; }
  MORE=(--prefix=kiste/box/dist/ "--add-file=$FIRMWARE" "--add-file=$FIRMWARE.sha256")
fi
git archive --format=tar.gz "${MORE[@]}" --prefix=kiste/ -o "$OUT" HEAD "${FILES[@]}"
echo "$OUT"
