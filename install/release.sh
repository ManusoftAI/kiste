#!/bin/bash
# Makes the firmware that `kiste box` and `kiste update` load: ./install/release.sh  ->  box/dist/release/kiste-firmware.tar.gz
# and .sha256. Attach both to a release on GitHub. It is built without your .env and WireGuard file, and then searched for them.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
B="${KISTE_CACHE:-$HOME/.cache/kiste}/release"
OUT="$ROOT/box/dist/release"
cd "$ROOT"
[ -z "$(git status --porcelain -- box)" ] || { echo "commit first" >&2; exit 1; }
mkdir -p "$B" "$OUT"
rsync -rlpc --delete --exclude managed_components --exclude build --exclude dist --exclude version.txt --exclude vendor --exclude ref \
  --exclude .cache --exclude seed.h --exclude secrets.h --exclude wg.h --exclude hotspot.h --exclude wireguard-box.conf "$ROOT/box/" "$B/"
for name in $(compgen -e BOX_ || true); do unset "$name"; done
SKIP_TESTS=1 KISTE_ENV_FILE=/dev/null KISTE_WG_CONF=/dev/null/none nice "$B/build.sh"
! grep -q "define SEED_" "$B/firmware/components/box_config/seed.h" || { echo "first settings are built in" >&2; exit 1; }
cd "$B/firmware/build"
cp "$B/dist/manifest.json" manifest.json
mapfile -t FILES < <(grep -oE '[^ ]+\.bin$' flash_args)
python3 "$ROOT/install/find_secrets.py" "${KISTE_LIVE:-$ROOT}" "${FILES[@]}"
tar --owner=0 --group=0 --numeric-owner -czf "$OUT/kiste-firmware.tar.gz" flash_args manifest.json "${FILES[@]}"
cd "$OUT"
sha256sum kiste-firmware.tar.gz > kiste-firmware.tar.gz.sha256
ls -l "$OUT"
