#pragma once
// When is the quota free again? Tests: tests/box/test_config.c
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include "box_lang.h"

// What is shown large: percent, or what the server gives instead ("$191")
static inline void used_text(char *out, size_t size, float used, const char *value)
{
    if (value[0]) snprintf(out, size, "%s", value);
    else if (used >= 0) snprintf(out, size, "%d %%", (int)(used * 100.0f + 0.5f));
    else snprintf(out, size, "-");
}

static inline void reset_text(char *out, size_t size, int64_t resets_at, int64_t now)
{
    if (resets_at <= 0) {
        out[0] = 0;
        return;
    }
    int64_t d = resets_at - now;
    if (d <= 0) {
        snprintf(out, size, "%s", tr("being reset right now"));
    } else if (d < 3600) {
        snprintf(out, size, tr("resets in %d min"), (int)((d + 59) / 60));
    } else if (d < 24 * 3600) {
        snprintf(out, size, tr("resets in %d h %d min"), (int)(d / 3600), (int)((d % 3600) / 60));
    } else if (d >= 7 * 24 * 3600) {
        time_t t = (time_t)resets_at;
        struct tm lt;
        localtime_r(&t, &lt);
        snprintf(out, size, tr("resets %d %s"), lt.tm_mday, tr_month(lt.tm_mon));
    } else {
        time_t t = (time_t)resets_at;
        struct tm lt;
        localtime_r(&t, &lt);
        snprintf(out, size, tr("resets %s %02d:%02d"), tr_day(lt.tm_wday), lt.tm_hour, lt.tm_min);
    }
}
