#include "ui_theme.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cJSON.h"

LV_FONT_DECLARE(ui_font_16);
LV_FONT_DECLARE(ui_font_20);
LV_FONT_DECLARE(ui_font_24);
LV_FONT_DECLARE(ui_font_28);
LV_FONT_DECLARE(ui_font_40);
LV_FONT_DECLARE(ui_mono_16);
LV_FONT_DECLARE(ui_mono_20);
LV_FONT_DECLARE(ui_mono_24);
LV_FONT_DECLARE(ui_mono_28);
LV_FONT_DECLARE(ui_mono_40);
LV_FONT_DECLARE(ui_font_88);
LV_FONT_DECLARE(ui_mono_88);
LV_IMAGE_DECLARE(img_ball_sunset);
LV_IMAGE_DECLARE(img_ball_neural);

#define N_(s) s   // is translated where it is shown (box_lang.h)
#define FONT_ROUND {&ui_font_16, &ui_font_20, &ui_font_24, &ui_font_28, &ui_font_40, &ui_font_88}
#define FONT_MONO  {&ui_mono_16, &ui_mono_20, &ui_mono_24, &ui_mono_28, &ui_mono_40, &ui_mono_88}

static const ui_theme_t s_all[] = {   // the first one is the default
#include "themes/sunset.h"
#include "themes/teal.h"
#include "themes/paper.h"
#include "themes/terminal.h"
#include "themes/neural.h"
};
#define BUILT_IN ((int)(sizeof(s_all) / sizeof(s_all[0])))

#define MAX_OWN 8
typedef struct { ui_theme_t t; char id[24], name[24]; } own_t;
static own_t *s_own[MAX_OWN];                 // from the microSD
static int s_own_n;
static const ui_theme_t *s_used = &s_all[0];

const ui_theme_t *ui_theme(void) { return s_used; }

const ui_theme_t *ui_theme_at(int i)
{
    if (i < 0) return NULL;
    if (i < BUILT_IN) return &s_all[i];
    return i - BUILT_IN < s_own_n ? &s_own[i - BUILT_IN]->t : NULL;
}

static const ui_theme_t *find(const char *id)
{
    const ui_theme_t *t;
    for (int i = 0; id && (t = ui_theme_at(i)); i++) {
        if (strcmp(t->id, id) == 0) return t;
    }
    return NULL;
}

void ui_theme_use(const char *id)
{
    const ui_theme_t *t = find(id);
    s_used = t ? t : &s_all[0];
}

// ------------------------------------------------------------------ Designs from a text

static bool color_of(const cJSON *j, uint32_t *out)   // "#ff5a36"
{
    if (!cJSON_IsString(j) || j->valuestring[0] != '#' || strlen(j->valuestring) != 7) return false;
    char *end;
    const unsigned long v = strtoul(j->valuestring + 1, &end, 16);
    if (*end || strspn(j->valuestring + 1, "0123456789abcdefABCDEF") != 6) return false;
    *out = (uint32_t)v;
    return true;
}

static bool choice_of(const cJSON *j, const char *const *words, int *out)
{
    for (int i = 0; cJSON_IsString(j) && words[i]; i++) {
        if (strcmp(words[i], j->valuestring) == 0) { *out = i; return true; }
    }
    return false;
}

const char *ui_theme_add(const char *json)
{
    static char wrong[64];
    static const char *const homes[] = {"ball", "tiles", "clock", NULL}, *const waves[] = {"bars", "blocks", "lines", NULL},
                      *const thinks[] = {"dots", "cursor", "net", NULL}, *const decos[] = {"none", "scanlines", "stars", NULL},
                      *const fonts[] = {"round", "mono", NULL};
    static const lv_font_t *const font_sets[][6] = {FONT_ROUND, FONT_MONO};
    if (s_own_n >= MAX_OWN) return "too many designs";
    cJSON *root = cJSON_Parse(json);
    if (!cJSON_IsObject(root)) { cJSON_Delete(root); return "not readable as JSON"; }
    const char *bad = NULL;
    own_t *o = calloc(1, sizeof(*o));
    const cJSON *id = cJSON_GetObjectItem(root, "id"), *name = cJSON_GetObjectItem(root, "name"), *base = cJSON_GetObjectItem(root, "base");
    const ui_theme_t *from = base ? find(cJSON_GetStringValue(base)) : &s_all[0];
    if (!o) bad = "no memory";
    else if (!cJSON_IsString(id) || !id->valuestring[0] || strlen(id->valuestring) >= sizeof(o->id)) bad = "id";
    else if (find(id->valuestring)) bad = "there is a design with this id already";
    else if (name && (!cJSON_IsString(name) || strlen(name->valuestring) >= sizeof(o->name))) bad = "name";
    else if (!from) bad = "base";
    if (bad) goto out;

    ui_theme_t *t = &o->t;
    *t = *from;
    strcpy(o->id, id->valuestring);
    strcpy(o->name, name && name->valuestring[0] ? name->valuestring : o->id);
    t->id = o->id;
    t->name = o->name;
    t->ball = NULL;   // the picture only fits the colours it was made for
    const struct { const char *key; uint32_t *at; int n; } colors[] = {
        {"bg", &t->bg, 1}, {"card", &t->card, 1}, {"pressed", &t->pressed, 1}, {"fg", &t->fg, 1}, {"dim", &t->dim, 1}, {"off", &t->off, 1},
        {"accent", &t->accent, 1}, {"accent2", &t->accent2, 1}, {"accent_pressed", &t->accent_pressed, 1}, {"ink", &t->ink, 1},
        {"ok", &t->ok, 1}, {"bad", &t->bad, 1}, {"warn", &t->warn, 1}, {"line", &t->line, 1}, {"logo", &t->logo, 1},
        {"ring", t->ring, 2}, {"palette", t->palette, 4}, {"listen", t->listen, UI_SHADES}, {"speak", t->speak, UI_SHADES},
    };
    for (const cJSON *j = root->child; j && !bad; j = j->next) {
        const char *k = j->string;
        bool ok = strcmp(k, "id") == 0 || strcmp(k, "name") == 0 || strcmp(k, "base") == 0;
        for (size_t c = 0; c < sizeof(colors) / sizeof(colors[0]); c++) {
            if (strcmp(k, colors[c].key) != 0) continue;
            const int n = cJSON_GetArraySize(j);   // fewer colours than places: stretched
            ok = colors[c].n == 1 ? color_of(j, colors[c].at) : cJSON_IsArray(j) && n > 0 && n <= colors[c].n;
            for (int i = 0; ok && colors[c].n > 1 && i < colors[c].n; i++) ok = color_of(cJSON_GetArrayItem(j, i * n / colors[c].n), &colors[c].at[i]);
        }
        int v;
        if (strcmp(k, "round") == 0 && (ok = cJSON_IsBool(j))) t->round = cJSON_IsTrue(j);
        if (strcmp(k, "icon_box") == 0 && (ok = cJSON_IsBool(j))) t->icon_box = cJSON_IsTrue(j);
        if (strcmp(k, "commands") == 0 && (ok = cJSON_IsBool(j))) t->commands = cJSON_IsTrue(j);
        if (strcmp(k, "border") == 0 && (ok = cJSON_IsNumber(j) && j->valueint >= 0 && j->valueint <= 4)) t->border = (uint8_t)j->valueint;
        if (strcmp(k, "home") == 0 && (ok = choice_of(j, homes, &v))) t->home = (ui_home_t)v;
        if (strcmp(k, "wave") == 0 && (ok = choice_of(j, waves, &v))) t->wave = (ui_wave_kind_t)v;
        if (strcmp(k, "think") == 0 && (ok = choice_of(j, thinks, &v))) t->think = (ui_think_kind_t)v;
        if (strcmp(k, "deco") == 0 && (ok = choice_of(j, decos, &v))) t->deco = (ui_deco_t)v;
        if (strcmp(k, "font") == 0 && (ok = choice_of(j, fonts, &v))) memcpy(t->font, font_sets[v], sizeof(t->font));
        if (!ok) { snprintf(wrong, sizeof(wrong), "\"%.40s\"", k); bad = wrong; }
    }
    if (!bad) { s_own[s_own_n++] = o; o = NULL; }
out:
    free(o);
    cJSON_Delete(root);
    return bad;
}

const lv_font_t *ui_font(int size)
{
    return s_used->font[size <= 16 ? 0 : size <= 20 ? 1 : size <= 24 ? 2 : size <= 28 ? 3 : size <= 40 ? 4 : 5];
}
