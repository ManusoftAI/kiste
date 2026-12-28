#include "meeting_list.h"

#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

static ml_state_t state_of(const char *s)
{
    static const struct { const char *name; ml_state_t state; } ALL[] = {
        {"arriving", ML_SENDING}, {"waiting", ML_WAITING}, {"writing", ML_WRITING}, {"failed", ML_FAILED},
        {"silent", ML_SILENT}, {"names", ML_NAMES}, {"gone", ML_GONE},
    };
    for (size_t i = 0; s && i < sizeof(ALL) / sizeof(ALL[0]); i++) if (strcmp(ALL[i].name, s) == 0) return ALL[i].state;
    return ML_READY;   // a newer server may know more states, they all come after this one
}

static double number(const cJSON *o, const char *key, double otherwise)
{
    const cJSON *n = cJSON_GetObjectItem(o, key);
    return cJSON_IsNumber(n) ? n->valuedouble : otherwise;
}

int ml_parse(const char *json, ml_item_t *out, int max)
{
    cJSON *j = cJSON_Parse(json);
    const cJSON *all = cJSON_GetObjectItem(j, "meetings"), *m;
    int n = cJSON_IsArray(all) ? 0 : -1;
    cJSON_ArrayForEach(m, all) {
        const char *id = cJSON_GetStringValue(cJSON_GetObjectItem(m, "id"));
        if (n < 0 || n >= max || !id || !id[0] || strlen(id) >= sizeof(out->id)) continue;
        ml_item_t *i = &out[n++];
        memset(i, 0, sizeof(*i));
        strcpy(i->id, id);
        const char *title = cJSON_GetStringValue(cJSON_GetObjectItem(m, "title"));
        size_t len = title ? strlen(title) : 0;
        if (len >= sizeof(i->title)) {   // not in the middle of a letter
            for (len = sizeof(i->title) - 1; len && ((unsigned char)title[len] & 0xC0) == 0x80; len--) {}
        }
        if (len) memcpy(i->title, title, len);
        i->t = (int64_t)number(m, "t", 0);
        i->seconds = (int)number(m, "s", 0);
        i->days = (int)number(m, "days", -1);
        i->state = state_of(cJSON_GetStringValue(cJSON_GetObjectItem(m, "state")));
        i->done = cJSON_IsTrue(cJSON_GetObjectItem(m, "done"));
    }
    cJSON_Delete(j);
    return n;
}

static int newer(const void *a, const void *b)
{
    const ml_item_t *x = a, *y = b;
    if (x->t != y->t) return x->t < y->t ? 1 : -1;
    return strcmp(y->id, x->id);
}

int ml_merge(const mf_card_t *card, int cards, const ml_item_t *server, int servers, const char *sending, ml_item_t *out,
             int max)
{
    int n = 0;
    for (int i = 0; i < cards && n < max; i++) {   // first of all: what is only here must not be missing
        ml_item_t it = {.t = card[i].t, .seconds = card[i].seconds, .days = -1};
        strcpy(it.id, card[i].id);
        it.state = strcmp(card[i].id, sending) == 0 ? ML_SENDING : ML_CARD;
        for (int k = 0; k < servers && card[i].sent; k++) {
            if (strcmp(server[k].id, card[i].id) == 0) it = server[k];
        }
        if (it.state != ML_GONE) out[n++] = it;
    }
    for (int k = 0; k < servers && n < max; k++) {
        bool here = false;
        for (int i = 0; i < cards && !here; i++) here = strcmp(server[k].id, card[i].id) == 0;
        if (!here && server[k].state != ML_GONE) out[n++] = server[k];
    }
    qsort(out, (size_t)n, sizeof(*out), newer);
    return n;
}

bool ml_night(const ml_times_t *times, int minute)
{
    const int from = times->quiet_from * 60, until = times->quiet_until * 60;
    if (minute < 0) return false;
    return from <= until ? minute >= from && minute < until : minute >= from || minute < until;
}

int ml_alarm(const ml_times_t *times, int tries, int seconds, int minute)
{
    static const int AGAIN_MIN[] = {5, 10, 20, 30, 60, 60, 120};
    if (tries < 0 || tries > (int)(sizeof(AGAIN_MIN) / sizeof(AGAIN_MIN[0]))) return 0;
    // An hour takes the server about 10 to 20 minutes, then come title and minutes
    const int wait = tries ? AGAIN_MIN[tries - 1] * 60 : times->first + seconds / 5;
    return minute >= 0 && ml_night(times, (minute + wait / 60) % (24 * 60)) ? 0 : wait;
}

bool ml_watch(int seconds)
{
    return seconds / 8 + 15 <= ML_WATCH_S;   // measured: 405 s took 47 s and the minutes 6 s (28 Dec 2026)
}

bool ml_news(ml_state_t state)
{
    // Also if nobody spoke: whoever waits for the gong would think that something is broken
    return state == ML_NAMES || state == ML_READY || state == ML_SILENT;
}
