# Firmware of the Kiste

ESP-IDF 6.1 on a Waveshare ESP32-S3-Touch-AMOLED-2.16. Build it with [`box/build.sh`](../build.sh) (needs only Docker), see the
[README](../../README.md#install). It started from Waveshare's factory firmware, see [NOTICE.md](../../NOTICE.md).

| Component | |
|---|---|
| `VoiceApp` | the voice engine: record, send, play, queue on the memory card. `voice_engine.c` is the heart |
| `UsageApp` | start screen with the switch ask, dictate, meeting, pages with tiles, quota, idle screen |
| `HistoryApp` | older conversations, to go on with, and dictations |
| `ServerApp`, `Settings` | choose a server; Wi-Fi, sound, display, storage, power, setup |
| `box_config` | everything that is stored: servers, networks, WireGuard, design, language. Texts in `lang/` |
| `box_service` | updates, status report, log, WireGuard, the setup page |
| `box_power` | battery, charging, sleep, the two keys |
| `box_ui` | designs, fonts, common elements |
| `system_status` | Wi-Fi: which network, when to scan |
| `bsp_extra`, `esp32_s3_touch_amoled_2_16`, `rtc_service`, `storage_service`, `usb_storage`, `app_fonts`, `ui_diagnostics` | board support, mostly from Waveshare |

`box_apps.cmake` says which apps are built, `main/main.cpp` starts everything. `partitions.csv`: two firmware slots, so a version that
does not start is replaced by the one before.

## From the key to the answer

1. The talk key wakes the chip from deep sleep. `app_main` sees that and records at once (`VoiceApp::earlyStart`), before the display runs.
2. Then in this order: display, stored settings, clock, memory card, designs, sound, the apps, Wi-Fi, updates and status (`box_service`), sleep
   (`box_power`), and last the key.
3. The recording goes to memory and to the card at the same time (`rec_queue.c`), as WAV under the ID it will have on the server.
4. `voice_engine.c` waits for Wi-Fi and, if needed, the tunnel, uploads, and asks for the parts of the answer. While one part is played
   the next is loaded. A press of the key ends every one of these steps within 0.4 seconds.
5. `VoiceApp.cpp` only shows what `ve_get_status` tells, ten times a second. It decides nothing.

## Tasks

| Task | Priority | |
|---|---|---|
| `voice` | 5, core 1 | the engine. Everything the user waits for |
| `mv_key` | 5 | reads the talk key every few milliseconds |
| `touch`, display (`esp_lv_adapter`) | 6 | input and drawing. All screens belong to the display task |
| `rq_writer` | 4 | writes the recording to the card, so that a slow card does not disturb it |
| `box_power` | 4 | battery, dimming, sleep |
| `box_ota`, `box_wg`, `system_status` | 3 | updates, tunnel, Wi-Fi |
| `box_status`, `server_check`, `box_sdlog` | 2 | reports, checking servers, log on the card |

## Rules that are easy to break

- **Memory.** Internal memory is scarce and Wi-Fi needs it: large buffers go to PSRAM, `heap_caps_malloc(…, MALLOC_CAP_SPIRAM)`. Only a task with its
  stack in internal memory may write to flash, that includes every `cfg_set_…` and NVS.
- **Display.** Everything `lv_…` belongs to the display task or needs `LvLockGuard`. No network, card or flash in a callback.
- **Sleep.** Whatever has to be finished keeps the box awake through `ve_keep_awake`, not with a timer of its own. Test it on battery: on the cable the box
  sleeps later.
- **Stored settings** only through `box_config.h`. They are in the internal memory, never on the card, because the card can be taken out.
- **Colours, fonts and symbols** only from `box_ui.h`, otherwise other designs break.

## See what it does

- `curl http://<ip>/info`: version, memory, signal, reason of the last restart. `/log` the log since the start, `/lastlog` the one before the last
  crash. Both need the token: `-H "Authorization: Bearer …"`.
- The box also sends its log to the server, `data/box-log/`. Over USB: `uvx esptool` for flashing, any serial monitor at 115200 for the log.
- While the display shows the setup, the box takes its settings over USB as well: one line `KISTE {"op": "state"}`, with the same requests as the
  setup page (`setup_api.h`), and it answers in the same way. `kiste box --settings` uses that. Close the serial monitor before.
- On the PC: `tests/box/run.sh <story>` prints the log of a simulated box, `tests/view/view.sh` draws the screens.

Your own app: [docs/extend.md](../../docs/extend.md#an-app-for-the-box). Tests on the PC: [docs/server.md](../../docs/server.md#tests).
