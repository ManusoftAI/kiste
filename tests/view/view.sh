#!/usr/bin/env bash
# See the screens of the box on the PC: tests/view/view.sh  ->  ~/.cache/kiste/view/{en,de}/<design>/all2.png
# Fails if a page stays black or a fast swipe counts as a tap. Needs the ESP-IDF image (C++).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
F="$(cd "$HERE/../../box/firmware" && pwd)"; C="$F/components"
M="$(readlink -f "$F/managed_components/lvgl__lvgl")"
OUT="${KISTE_CACHE:-$HOME/.cache/kiste}/view"; mkdir -p "$OUT/lvgl"
CJ="$(readlink -f "$F/managed_components/espressif__cjson/cJSON")"
I=(-I"$CJ" -I"$HERE" -I"$M" -I"$C/box_ui/include" -I"$C/box_config/include" -I"$C/UsageApp" -I"$C/ServerApp" -I"$C/MeetingApp" -I"$C/HistoryApp" -I"$C/Settings/ui" -I"$F/main"
   -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE)
cc_all() { (cd "$1" && shift && printf '%s\0' "$@" | xargs -0 -P 3 -n 8 gcc -O1 -w "${I[@]}" -c 2> >(grep 'error:' >&2)); }
if [ ! -e "$OUT/lv.a" ]; then   # LVGL itself: only once
  mapfile -d '' SRC < <(find "$M/src" -name '*.c' -print0)
  cc_all "$OUT/lvgl" "${SRC[@]}"
  ar rcs "$OUT/lv.a" "$OUT"/lvgl/*.o
fi
mkdir -p "$OUT/o"
cc_all "$OUT/o" "$CJ/cJSON.c" "$C"/box_ui/*.c "$C"/box_ui/fonts/*.c "$C/box_config/box_lang.c" "$C/UsageApp/tiles_view.c" "$C/ServerApp/server_view.c" "$C/MeetingApp/meeting_view.c" "$C/MeetingApp/meeting_list_view.c" "$C/MeetingApp/meeting_page_view.c" "$C/HistoryApp/history_view.c" \
  "$C"/Settings/assets/{wifi_1,wifi_4,logo}.c "$C"/VoiceApp/fonts/ui_font_{16,20,24,28,40}.c
cd "$OUT"
docker run --rm --user "$(id -u):$(id -g)" --entrypoint /bin/bash -v "$HERE:$HERE:ro" -v "$F:$F:ro" -v "$M:$M:ro" -v "$OUT:$OUT" \
  -w "$OUT" espressif/idf:v6.1 -c 'g++ -std=gnu++20 -O1 -w -static-libstdc++ -static-libgcc "$@" o/*.o lv.a -lm -o view 2>cc.log || { cat cc.log; exit 1; }; for l in en de; do for d in sunset teal paper terminal neural; do mkdir -p $l/$d; (cd $l/$d && KISTE_LANG=$l KISTE_DESIGN=$d ../../view) || exit 1; done; done' \
  _ "${I[@]}" "$HERE/view.cpp"
for l in en de; do for d in sunset teal paper terminal neural; do (cd "$l/$d" && python3 "$HERE/png.py"); done; done
echo "Picture: $OUT/{en,de}/<design>/all2.png"
