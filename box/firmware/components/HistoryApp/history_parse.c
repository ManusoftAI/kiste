#include "history_parse.h"

#include <string.h>
#include "cJSON.h"

static void copy(char *out, const char *s, size_t n)   // never half a character
{
    const size_t len = s ? strlen(s) : 0;
    if (len < n) {
        memcpy(out, s ? s : "", len + 1);
        return;
    }
    size_t end = n - 4;   // room for "…"
    while (end && ((unsigned char)s[end] & 0xC0) == 0x80) end--;
    memcpy(out, s, end);
    strcpy(out + end, "\xE2\x80\xA6");
}

static const char *str(const cJSON *o, const char *key)
{
    const char *s = cJSON_GetStringValue(cJSON_GetObjectItem(o, key));
    return s ? s : "";
}

static double num(const cJSON *o, const char *key)
{
    const cJSON *n = cJSON_GetObjectItem(o, key);
    return cJSON_IsNumber(n) ? n->valuedouble : 0;
}

static bool usable(const char *id, size_t size)   // it becomes part of an address
{
    return id[0] && strlen(id) < size &&
           strspn(id, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_.") == strlen(id);
}

static int items(const cJSON *list, bool talks, hp_item_t *out, int max)
{
    if (!cJSON_IsArray(list)) return -1;
    int n = 0;
    const cJSON *o;
    cJSON_ArrayForEach(o, list) {
        const char *id = str(o, "id");
        if (n == max) break;
        if (!usable(id, sizeof(out->id))) continue;
        hp_item_t *it = &out[n++];
        memset(it, 0, sizeof(*it));   // compared as a whole
        strcpy(it->id, id);
        const char *sum = str(o, "summary");
        copy(it->text, !talks ? str(o, "text") : sum[0] ? sum : str(o, "title"), sizeof(it->text));
        for (char *c = it->text; *c; c++) if (*c == '\n') *c = ' ';
        it->t = (int64_t)num(o, "t");
        it->n = (int)num(o, "n");
        it->on = cJSON_IsTrue(cJSON_GetObjectItem(o, "on"));
    }
    return n;
}

int hp_talks(const char *json, hp_item_t *out, int max)
{
    cJSON *j = cJSON_Parse(json);
    const int n = items(cJSON_GetObjectItem(j, "conversations"), true, out, max);
    cJSON_Delete(j);
    return n;
}

int hp_texts(const char *json, hp_item_t *out, int max, int *days)
{
    cJSON *j = cJSON_Parse(json);
    const int n = items(cJSON_GetObjectItem(j, "dictations"), false, out, max);
    *days = (int)num(j, "days");
    cJSON_Delete(j);
    return n;
}

int hp_turns(const char *json, hp_turn_t *out, int max)
{
    cJSON *j = cJSON_Parse(json);
    const cJSON *turns = cJSON_GetObjectItem(j, "turns");
    int n = -1;
    if (cJSON_IsArray(turns)) {
        const int all = cJSON_GetArraySize(turns);
        n = all < max ? all : max;
        for (int i = 0; i < n; i++) {
            const cJSON *t = cJSON_GetArrayItem(turns, all - n + i);
            const char *job = str(t, "job");
            memset(&out[i], 0, sizeof(out[i]));   // compared as a whole
            if (usable(job, sizeof(out[i].job))) strcpy(out[i].job, job);
            copy(out[i].question, str(t, "question"), HP_TEXT);
            copy(out[i].answer, str(t, "answer"), HP_TEXT);
        }
    }
    cJSON_Delete(j);
    return n;
}

bool hp_text(const char *json, char *out, size_t n)
{
    cJSON *j = cJSON_Parse(json);
    const char *s = str(j, "text");
    const bool there = s[0];
    copy(out, s, n);
    cJSON_Delete(j);
    return there;
}

bool hp_inserted(const char *json)
{
    cJSON *j = cJSON_Parse(json);
    const bool yes = str(j, "inserted")[0];
    cJSON_Delete(j);
    return yes;
}
