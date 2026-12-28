#!/usr/bin/env bash
# Generates the fonts (Montserrat + umlauts/Latin-1 + LVGL symbols) in firmware/components/VoiceApp/fonts,
# and DejaVu Sans Mono for the design "Terminal" in box_ui/fonts (a bit smaller, as wide as Montserrat; symbols from there).
# Sources: LVGL (scripts/built_in_font), there after the first build. Needs Docker (node image).
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
RANGE="0x20-0x7E,0xA0-0xFF,0x2013,0x2014,0x2018,0x2019,0x201A,0x201C,0x201D,0x201E,0x2022,0x2026,0x20AC"
SYMS="61441,61448,61451,61452,61452,61453,61457,61459,61461,61465,61468,61473,61478,61479,61480,61502,61507,61512,61515,61516,61517,61521,61522,61523,61524,61543,61544,61550,61552,61553,61556,61559,61560,61561,61563,61587,61589,61636,61637,61639,61641,61664,61671,61674,61683,61724,61732,61787,61931,62016,62017,62018,62019,62020,62087,62099,62212,62189,62810,63426,63650,61744,61555,62461,61475,61463,61869,61634,62003,61829,61530,61632,61720,61574"
for SIZE in 16 20 24 28 40; do
  docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -e npm_config_cache=/tmp/npm \
    -v "$(readlink -f "$HERE/firmware/managed_components/lvgl__lvgl")/scripts/built_in_font:/src:ro" -v "$HERE/firmware/components/VoiceApp/fonts:/out" node:22-alpine \
    npx -y lv_font_conv@1.5.3 --no-compress --bpp 4 --size $SIZE \
      --font /src/Montserrat-Medium.ttf -r "$RANGE" \
      --font /src/FontAwesome5-Solid+Brands+Regular.woff -r "$SYMS" \
      --format lvgl --lv-include lvgl.h --lv-font-name ui_font_$SIZE -o /out/ui_font_$SIZE.c --force-fast-kern-format
done
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -e npm_config_cache=/tmp/npm \
  -v "$(readlink -f "$HERE/firmware/managed_components/lvgl__lvgl")/scripts/built_in_font:/src:ro" -v "$HERE/firmware/components/box_ui/fonts:/out" node:22-alpine \
  sh -c 'cd /tmp && npm install --silent --no-save dejavu-fonts-ttf@2.37.3 && for P in 16:14 20:17 24:20 28:24 40:34; do
    npx -y lv_font_conv@1.5.3 --no-compress --bpp 4 --size ${P#*:} --font node_modules/dejavu-fonts-ttf/ttf/DejaVuSansMono.ttf -r "$0" \
      --format lvgl --lv-include lvgl.h --lv-font-name ui_mono_${P%:*} --lv-fallback ui_font_${P%:*} -o /out/ui_mono_${P%:*}.c || exit 1; done
    for F in font:/src/Montserrat-Medium.ttf:88 mono:node_modules/dejavu-fonts-ttf/ttf/DejaVuSansMono.ttf:76; do   # only for the clock
    N=${F%%:*}; S=${F##*:}; F=${F#*:}
    npx -y lv_font_conv@1.5.3 --no-compress --bpp 4 --size $S --font ${F%:*} -r 0x2D,0x30-0x3A --format lvgl --lv-include lvgl.h \
      --lv-font-name ui_${N}_88 -o /out/ui_${N}_88.c || exit 1; done' "$RANGE"
