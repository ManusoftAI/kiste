// Languages of the box. To add one: copy lang/de.h, translate the right-hand column, and add it here in two places.
// Its letters must be in the fonts (box/fonts.sh, at the moment Latin-1). The setup page has its own texts: setup.html.
#include "box_lang.h"

#include <stddef.h>
#include <string.h>
#include "box_config.h"

typedef struct { const char *en, *text; } text_t;
static const text_t DE[] = {
#include "lang/de.h"
};

static const struct { const char *code; const text_t *texts; size_t n; } LANGS[] = {
    {"en", NULL, 0},
    {"de", DE, sizeof(DE) / sizeof(DE[0])},
};
#define LANG_COUNT (int)(sizeof(LANGS) / sizeof(LANGS[0]))

const char *lang_code(int i) { return i >= 0 && i < LANG_COUNT ? LANGS[i].code : NULL; }

static int lang_index(const char *code)
{
    for (int i = 0; i < LANG_COUNT; i++) {
        if (strcmp(LANGS[i].code, code) == 0) return i;
    }
    return -1;
}

bool lang_known(const char *code) { return lang_index(code) >= 0; }

static int s_used_lang = -1;   // does not change while the box is running

const char *tr(const char *english)
{
    if (s_used_lang < 0) {
        const int i = lang_index(cfg_lang());
        s_used_lang = i < 0 ? 0 : i;
    }
    for (size_t i = 0; i < LANGS[s_used_lang].n; i++) {
        if (strcmp(LANGS[s_used_lang].texts[i].en, english) == 0) return LANGS[s_used_lang].texts[i].text;
    }
    return english;
}

const char *tr_day(int wday)
{
    static const char *const days[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    return wday >= 0 && wday < 7 ? tr(days[wday]) : "";
}

const char *tr_month(int mon)
{
    static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                         "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    return mon >= 0 && mon < 12 ? tr(months[mon]) : "";
}
