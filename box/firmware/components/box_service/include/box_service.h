#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
// Services of the box besides the user interface:
//  - ring buffer for the log (from the start on), available with GET /log
//  - updates over Wi-Fi from the server (manifest + image), with a way back to the old version
//  - small web server on port 80: GET /info, GET /log, POST /ota (token needed for /log and /ota)
#ifdef __cplusplus
extern "C" {
#endif

void box_log_capture_start(void);   // as early as possible in app_main
#define BOX_LOG_SIZE (48 * 1024)
const char *box_log_previous(size_t *len);   // of the last run, NULL = none
size_t box_log_read_since(uint64_t *pos, char *out, size_t max);   // log text from *pos on (for the upload)
bool box_ota_busy(void);                                          // an update is loading or restarting the box
// Log on the microSD (box_sdlog.c): one file per start, upload also for earlier starts
void box_sdlog_start(void);                   // in box_service_start
void box_sdlog_flush(void);                   // write now (e.g. before deep sleep)
bool box_sdlog_active(void);                  // the card could be used at the last write
uint32_t box_boot_id(void);                   // start counter (NVS), name of the log file
// next piece not uploaded yet (oldest starts first); 0 = nothing left
size_t box_sdlog_next(uint32_t *boot, uint32_t *pos, char *out, size_t max);
void box_sdlog_sent(uint32_t boot, uint32_t end);   // the server has it up to end
void box_service_start(void);       // after the start of the user interface
const char *box_version(void);
const char *box_device(void);       // tells several boxes at one server apart
typedef struct {
    bool active;       // is loading an update
    int percent;       // 0..100
    bool restarting;   // done, restart is about to come
} box_ota_progress_t;
void box_ota_get_progress(box_ota_progress_t *out);   // for the display

const char *box_server_url(void);   // e.g. http://192.168.1.27:10041
const char *box_token(void);        // bearer token for the server
bool box_wg_wanted(void);           // the chosen server needs the tunnel in the current Wi-Fi
bool box_server_path(void);         // ... and it is up: before, the token might go to a stranger's device
bool box_home_path(void);           // the same for the first server (updates, state, log)
bool box_wg_enabled(void);
bool box_wg_connected(void);
void box_wg_notify(void);           // look at the tunnel again now

// Called as soon as an update begins to load (e.g. for a sound)
void box_service_set_ota_start_cb(void (*cb)(void));
/** true = in a conversation: updates wait for so long (begin and restart). */
void box_service_set_busy_cb(bool (*cb)(void));
/** While true they wait without a limit: a meeting can take hours. */
void box_service_no_restart(bool on);

#ifdef __cplusplus
}
#endif
