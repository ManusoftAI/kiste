#!/usr/bin/env bash
# Test the logic of the firmware on the PC, without a box and without ESP-IDF. One story with its log: run.sh <name>
# COVERAGE=<folder>: also counts which lines have run, see tests/coverage.sh
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
C="$HERE/../../box/firmware/components"
CJSON="$HERE/../../box/firmware/managed_components/espressif__cjson/cJSON"
[ -f "$CJSON/cJSON.c" ] || { echo "cJSON is missing: run box/idf.sh reconfigure once" >&2; exit 1; }
OUT="$(mktemp -d)"
trap 'rm -r -- "$OUT"' EXIT
SAN=(-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wno-unused -Wno-format -Wno-unused-result -Werror=implicit-function-declaration ${COVERAGE:+--coverage -DKISTE_COVERAGE -fprofile-update=atomic})
INC=(-I"$HERE/stubs" -I"$HERE" -I"$CJSON" -I"$C/VoiceApp" -I"$C/box_power/include" -I"$C/box_service/include"
     -I"$C/box_config/include" -I"$C/UsageApp" -I"$C/../main")
FLAGS=(-std=gnu17 "${SAN[@]}" -D_GNU_SOURCE -DRQ_ROOT='"sdcard"' -DSDLOG_ROOT='"sdcard"' -DBOX_STATUS_REPORT=0 "${INC[@]}")
export ASAN_OPTIONS=detect_leaks=0   # the simulation leaves stories with longjmp

# All steps at the same time, each with its own output; at the end show what went wrong
PIDS=(); NAMES=()
start() { local n="$1"; shift; "$@" > "$OUT/$n.log" 2>&1 & PIDS+=($!); NAMES+=("$n"); }
finish() {
  local bad=0
  for i in "${!PIDS[@]}"; do
    if wait "${PIDS[$i]}"; then [ -z "${1:-}" ] || tail -n 1 "$OUT/${NAMES[$i]}.log"
    else bad=1; echo "== ${NAMES[$i]}"; cat "$OUT/${NAMES[$i]}.log"; fi
  done
  PIDS=(); NAMES=()
  return $bad
}
start c-engine gcc "${FLAGS[@]}" -o "$OUT/engine" "$HERE/test_engine.c" "$HERE/sim.c" "$C/VoiceApp/rec_queue.c" "$C/box_config/box_lang.c" "$CJSON/cJSON.c" -lm
if [ $# -gt 0 ]; then finish; "$OUT/engine" "$@"; exit; fi
start c-queue gcc "${FLAGS[@]}" -o "$OUT/queue" "$HERE/test_queue.c" "$HERE/sim.c" "$CJSON/cJSON.c" -lm
start c-key gcc -std=gnu17 "${SAN[@]}" "${INC[@]}" -o "$OUT/key" "$HERE/test_key.c" "$C/VoiceApp/key_logic.c"
start c-probe gcc -std=gnu17 "${SAN[@]}" -D_GNU_SOURCE -I"$C/VoiceApp" -I"$C/box_service/include" -o "$OUT/probe" "$HERE/test_probe.c" "$C/VoiceApp/net_probe.c" "$C/box_service/local_name.c"
start c-local gcc -std=gnu17 "${SAN[@]}" -D_GNU_SOURCE -I"$C/box_service/include" -o "$OUT/local" "$HERE/test_local_name.c" -lpthread
start c-update gcc -std=gnu17 "${SAN[@]}" -I"$C/box_service/include" -o "$OUT/update" "$HERE/test_update.c"
start c-wifi gcc -std=gnu17 "${SAN[@]}" -I"$C/system_status/include" -o "$OUT/wifi" "$HERE/test_wifi_retry.c"
start c-power gcc -std=gnu17 "${SAN[@]}" -I"$C/system_status/include" -o "$OUT/power" "$HERE/test_wifi_power.c"
start c-log gcc "${FLAGS[@]}" -o "$OUT/log" "$HERE/test_log.c"
start c-meeting gcc -std=gnu17 "${SAN[@]}" -D_GNU_SOURCE -DMF_ROOT='"sdcard"' -I"$C/MeetingApp" -I"$CJSON" -o "$OUT/meeting" "$HERE/test_meeting.c" "$C/MeetingApp/meeting_file.c" "$C/MeetingApp/meeting_list.c" "$CJSON/cJSON.c" -lm
start c-history gcc -std=gnu17 "${SAN[@]}" -D_GNU_SOURCE -I"$C/HistoryApp" -I"$CJSON" -o "$OUT/history" "$HERE/test_history.c" "$C/HistoryApp/history_parse.c" "$CJSON/cJSON.c" -lm
start c-hload gcc "${FLAGS[@]}" -I"$C/HistoryApp" -o "$OUT/hload" "$HERE/test_history_load.c" "$C/HistoryApp/history_parse.c" "$CJSON/cJSON.c" -lm
MEET=("${FLAGS[@]}" -DMF_ROOT='"sdcard"' -I"$C/MeetingApp" "$C/MeetingApp/meeting_file.c")
start c-recorder gcc "${MEET[@]}" -o "$OUT/recorder" "$HERE/test_recorder.c" -lm
start c-upload gcc "${MEET[@]}" -o "$OUT/upload" "$HERE/test_upload.c" "$C/MeetingApp/meeting_list.c" "$CJSON/cJSON.c" -lm
start c-cursor gcc "${FLAGS[@]}" -o "$OUT/cursor" "$HERE/test_cursor.c" "$CJSON/cJSON.c" -lm
start c-config gcc "${FLAGS[@]}" -o "$OUT/config" "$HERE/test_config.c" "$CJSON/cJSON.c" -lm
start c-design gcc -std=gnu17 "${SAN[@]}" -D_GNU_SOURCE -I"$HERE/stubs" -I"$CJSON" -I"$C/box_ui/include" -o "$OUT/design" "$HERE/test_design.c" "$CJSON/cJSON.c" -lm
finish
start design "$OUT/design" "$HERE"/../../docs/designs/*.json
start queue "$OUT/queue"
start key "$OUT/key"
start probe "$OUT/probe"
start local "$OUT/local"
start update "$OUT/update"
start wifi "$OUT/wifi"
start power "$OUT/power"
start log "$OUT/log"
start config "$OUT/config"
start cursor "$OUT/cursor"
start meeting "$OUT/meeting"
start history "$OUT/history"
start hload "$OUT/hload"
start recorder "$OUT/recorder"
start upload "$OUT/upload"
SHARDS=4
for ((i = 0; i < SHARDS; i++)); do start "engine$i" "$OUT/engine" --part "$i" "$SHARDS"; done
FAILED=0
finish show || FAILED=1
if [ -n "${COVERAGE:-}" ]; then
  uvx -q gcovr --root "$(realpath "$HERE/../..")" --filter "$(realpath "$C")/" --merge-mode-functions merge-use-line-min --gcov-ignore-errors no_working_dir_found --lcov "$COVERAGE/box.lcov" "$OUT" 2> "$OUT/gcovr.log" ||
    { cat "$OUT/gcovr.log" >&2; exit 1; }
fi
exit $FAILED
