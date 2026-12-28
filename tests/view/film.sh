#!/usr/bin/env bash
# Renders the film for the README: tests/view/film.sh <folder with the sound, see film.py> [folder for the result]
# tests/view/film.sh --stills [design.json ...]: instead every design as a picture, ~/.cache/kiste/view/film/designs.png
# The screens are the real ones (see film.cpp), only the voice engine is played. Needs the ESP-IDF image (C++).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
F="$(cd "$HERE/../../box/firmware" && pwd)"; C="$F/components"
M="$(readlink -f "$F/managed_components/lvgl__lvgl")"
VIEW="${KISTE_CACHE:-$HOME/.cache/kiste}/view"; OUT="$VIEW/film"; mkdir -p "$OUT/o"
if [ "${1:-}" != --stills ]; then SOUND="$(cd "${1:?folder with the sound}" && pwd)"; TO="${2:-$OUT}"; fi
[ -e "$VIEW/lv.a" ] || "$HERE/view.sh"   # LVGL itself
CJ="$(readlink -f "$F/managed_components/espressif__cjson/cJSON")"
I=(-I"$CJ" -I"$HERE/stubs" -I"$HERE" -I"$M" -I"$C/box_ui/include" -I"$C/box_config/include" -I"$C/box_power/include" -I"$C/box_service/include"
   -I"$C/system_status/include" -I"$C/system_status" -I"$C/UsageApp" -I"$C/VoiceApp" -DLV_CONF_INCLUDE_SIMPLE -DLV_LVGL_H_INCLUDE_SIMPLE)
(cd "$OUT/o" && gcc -O1 -w "${I[@]}" -c "$CJ/cJSON.c" "$C"/box_ui/*.c "$C"/box_ui/fonts/*.c "$C/box_config/box_lang.c" "$C/UsageApp/tiles_view.c" "$C/UsageApp/modes_view.c" "$C/UsageApp/idle_view.c" \
  "$C/VoiceApp/key_logic.c" "$C/VoiceApp/assets/img_app_voice.c" "$F/main/assets/img_boot_kiste.c" "$C"/VoiceApp/fonts/*.c 2> >(grep "error:" >&2))
docker run --rm --user "$(id -u):$(id -g)" --entrypoint /bin/bash -v "$HERE:$HERE:ro" -v "$F:$F:ro" -v "$M:$M:ro" -v "$VIEW:$VIEW" -w "$OUT" \
  espressif/idf:v6.1 -c 'g++ -std=gnu++20 -O1 -w -static-libstdc++ -static-libgcc "$@" o/*.o ../lv.a -lm -o film 2>cc.log || { grep -m 20 -A3 -E "error:|undefined reference" cc.log; exit 1; }' \
  _ "${I[@]}" "$HERE/film.cpp" "$C/VoiceApp/VoiceApp.cpp" "$C/UsageApp/StartScreen.cpp"
if [ "$1" = --stills ]; then
  shift; OWN=(); for f in "$@"; do OWN+=("$(readlink -f "$f")"); done
  mkdir -p "$OUT/stills"; cd "$OUT/stills"; "$OUT/film" --stills "${OWN[@]}"
  uv run -q --no-project --with pillow python "$HERE/sheet.py" "$OUT/stills" "$OUT/designs.png"; exit
fi
uv run --no-project --with "av<16" --with numpy --with pillow python "$HERE/film.py" "$OUT/film" "$SOUND" "$TO"
