#!/usr/bin/env bash
# Build the firmware from a worktree without touching the project folder that is in use.
#   box/branch.sh          build (~/.cache/kiste/boxbuild)
#   box/branch.sh push     also put it into the folder in use and let the box fetch the update
# Folder in use: KISTE_LIVE, otherwise the main checkout. Your own values (BOX_SERVER_URL, ...): config/box.env
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(git -C "$HERE" rev-parse --show-toplevel)"
LIVE="${KISTE_LIVE:-$(git -C "$HERE" worktree list --porcelain | sed -n '1s/^worktree //p')/$(realpath --relative-to="$ROOT" "$HERE/..")}"
B="${KISTE_CACHE:-$HOME/.cache/kiste}/boxbuild"
[ -e "$LIVE/.env" ] || { echo "No folder in use: $LIVE" >&2; exit 1; }
if [ -f "$HERE/../config/box.env" ]; then set -a; . "$HERE/../config/box.env"; set +a; fi
mkdir -p "$B"
# By content, without time stamps: with -a a change that was taken back keeps its old date and is not built again.
# --delete: a component that was removed would still be built. What is excluded stays (.cache: compiler cache).
rsync -rlpc --delete --exclude managed_components --exclude build --exclude dist \
  --exclude version.txt --exclude seed.h --exclude vendor --exclude ref --exclude .cache "$HERE/" "$B/"
SKIP_TESTS=1 KISTE_ENV_FILE="$LIVE/.env" KISTE_WG_CONF="$LIVE/box/wireguard-box.conf" nice "$B/build.sh"
[ "${1:-}" = push ] || exit 0
D="$LIVE/box/dist"
OLD="$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["version"])' "$D/manifest.json")"
[ -e "$D/firmware-$OLD.bin" ] || { cp "$D/firmware.bin" "$D/firmware-$OLD.bin"; cp "$D/manifest.json" "$D/manifest-$OLD.json"; }
for f in firmware.bin manifest.json; do cp "$B/dist/$f" "$D/$f.tmp" && mv "$D/$f.tmp" "$D/$f"; done
TOKEN="$(sed -n -E 's/^(KISTE|VOICE)_TOKEN=//p' "$LIVE/.env" | head -1 | tr -d "\"' ")"
IP="$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["ip"])' "$LIVE/data/box.json")"
curl -fsS -m 8 -X POST -H "Authorization: Bearer $TOKEN" "http://$IP/ota" || echo "The box is asleep, it gets the update when it wakes up"
