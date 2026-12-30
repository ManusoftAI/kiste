#pragma once
// Values that can be tried out without new firmware: [box] in kiste.toml on the first server. The box fetches them together with
// the look for an update, at every start and every 15 minutes, and remembers them. What the server does not name has its default.
// kiste/box.py knows the same names and limits, a test compares them.
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

//    name                 default  min   max
#define BOX_TUNES(X) \
    X(dim_after,                20,    5, 3600)  /* s without use until the display is dimmed. On the cable all three count twice */ \
    X(dark_after,               60,    5, 3600)  /* s until it goes off */ \
    X(sleep_after,              60,   20, 3600)  /* s until deep sleep. Not less: a start has to be long enough to fetch a new value */ \
    X(dim_brightness,           10,    1,  100)  /* % */ \
    X(battery_warning,          15,    5,   50)  /* % */ \
    X(late_answers,              6,    1,   48)  /* h: older missed answers are not read out any more */ \
    X(done_sound,                0,    0,    1)  /* 1: three notes at the end of an answer, also while the display is on. In the dark always */ \
    X(meeting_look_after,      180,   30, 3600)  /* s asleep until the first look whether a meeting is written down, plus 1/5 of its length */ \
    X(quiet_from,               22,    0,   23)  /* o'clock: no gong for a meeting from here on. The same as quiet_until = never quiet */ \
    X(quiet_until,               8,    0,   23) \
    X(roam_below,              -72,  -90,  -50)  /* dBm: with a weaker signal the box looks for a better access point */ \
    X(roam_gain,                 8,    3,   30)  /* dB it has to be better */ \
    X(wifi_power,               11,    2,   20)  /* dBm: transmit power where the signal is good, 20 = always full, see wifi_power.h */

enum {
#define X(name, def, min, max) TUNE_##name,
    BOX_TUNES(X)
#undef X
    TUNES
};

struct cJSON;
int cfg_tune(int which);                          // TUNE_...
bool cfg_tunes_set(const struct cJSON *config);   // {"sleep_after": 30, ...}: true = something has changed
void cfg_screen_times(int *dim, int *dark, int *sleep);   // in s, in this order at any rate: only a dark box falls asleep

#ifdef __cplusplus
}
#endif
