// The moving parts and the ground of the designs. All of it is drawn by hand in the draw event: hardly any memory, and
// only what lies in the strip being drawn (the box draws in strips of a few lines).
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "src/misc/cache/instance/lv_image_cache.h"   // lvgl.h leaves it out
#include "box_ui.h"

#define FRAME_MS 60

static bool visible(lv_layer_t *layer, const lv_area_t *a)
{
    const lv_area_t *c = &layer->_clip_area;
    return a->x1 <= c->x2 && a->x2 >= c->x1 && a->y1 <= c->y2 && a->y2 >= c->y1;
}

static void fill(lv_layer_t *layer, int x, int y, int w, int h, uint32_t color, lv_opa_t opa, int radius)
{
    const lv_area_t a = {x, y, x + w - 1, y + h - 1};
    if (w <= 0 || h <= 0 || !visible(layer, &a)) return;
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.bg_opa = opa;
    d.radius = radius;
    lv_draw_rect(layer, &d, &a);
}

static void line(lv_layer_t *layer, float x1, float y1, float x2, float y2, int width, uint32_t color, lv_opa_t opa)
{
    const lv_area_t a = {(int)LV_MIN(x1, x2) - width, (int)LV_MIN(y1, y2) - width, (int)LV_MAX(x1, x2) + width, (int)LV_MAX(y1, y2) + width};
    if (!visible(layer, &a)) return;
    lv_draw_line_dsc_t d;
    lv_draw_line_dsc_init(&d);
    d.p1.x = x1; d.p1.y = y1; d.p2.x = x2; d.p2.y = y2;
    d.width = width;
    d.color = lv_color_hex(color);
    d.opa = opa;
    lv_draw_line(layer, &d);
}

static uint32_t mix(uint32_t bg, uint32_t c, int percent)   // opaque instead of transparent: cheaper to draw
{
    uint32_t out = 0;
    for (int s = 0; s < 24; s += 8) out |= (((bg >> s & 255) * (100 - percent) + (c >> s & 255) * percent) / 100) << s;
    return out;
}

// ------------------------------------------------------------------ What becomes of what is said

const char *ui_look_symbol(ui_look_t look)   // FontAwesome, see box/fonts.sh
{
    static const char *const symbols[UI_LOOKS] = {"\xEF\x84\xB0" /* microphone */, LV_SYMBOL_EDIT, "\xEF\x83\x80" /* people */, "\xEF\x84\x98" /* smile */, ""};
    return symbols[look];
}

static void look_stops(ui_look_t look, uint32_t out[UI_STOPS])
{
    static const uint32_t red[UI_STOPS] = {0xFF7A59, 0xF0514A, 0xE03A42, 0xBE123C};
    const ui_theme_t *t = ui_theme();
    if (look == UI_REC || t->look[look][0]) {
        memcpy(out, look == UI_REC ? red : t->look[look], sizeof(red));
        return;
    }
    const uint32_t from = look == UI_ASK ? t->accent : t->palette[look == UI_DICTATION ? 3 : look == UI_MEETING ? 2 : 1];
    const uint32_t to = look == UI_ASK && t->accent2 ? t->accent2 : from;
    for (int i = 0; i < UI_STOPS; i++) out[i] = mix(from, to, i * 100 / (UI_STOPS - 1));
}

static uint32_t between(const uint32_t stops[UI_STOPS], int at)   // at 0..255
{
    const int t = at * (UI_STOPS - 1), i = LV_MIN(t / 255, UI_STOPS - 2);
    return mix(stops[i], stops[i + 1], (t - i * 255) * 100 / 255);
}

uint32_t ui_look_color(ui_look_t look)
{
    uint32_t stops[UI_STOPS];
    look_stops(look, stops);
    return stops[ui_theme()->look[UI_ASK][0] ? 1 : 0];
}

// ------------------------------------------------------------------ Ground

static void ground_cb(lv_event_t *e)
{
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target_obj(e), &o);
    if (ui_theme()->deco == UI_DECO_SCANLINES) {
        const uint32_t c = mix(UI_BG, UI_ACCENT, 5);
        for (int y = o.y1; y <= o.y2; y += 5) fill(layer, o.x1, y, lv_area_get_width(&o), 2, c, LV_OPA_COVER, 0);
    } else if (ui_theme()->deco == UI_DECO_STARS) {
        uint32_t r = 7;
        for (int i = 0; i < 48; i++) {
            r = r * 1103515245u + 12345u;
            const int x = r >> 8 & 511, y = r >> 18 & 511, s = 1 + i % 3 / 2;
            if (x < 480 && y < 480) fill(layer, o.x1 + x, o.y1 + y, s, s, mix(UI_BG, UI_FG, 20 + i % 4 * 12), LV_OPA_COVER, 0);
        }
    }
}

void ui_set_background(lv_obj_t *obj)
{
    lv_obj_set_style_bg_color(obj, lv_color_hex(UI_BG), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_remove_event_cb(obj, ground_cb);
    if (ui_theme()->deco != UI_DECO_NONE) lv_obj_add_event_cb(obj, ground_cb, LV_EVENT_DRAW_MAIN_END, NULL);
}

// ------------------------------------------------------------------ Things that move

typedef struct {
    lv_timer_t *timer;
    bool big, speaking;
    int target, level, frame;   // level 0..100
    bool own;                   // colours of its own
    uint32_t colors[UI_SHADES];
} motion_t;

static void motion_gone(lv_event_t *e)
{
    motion_t *m = lv_event_get_user_data(e);
    lv_timer_delete(m->timer);
    lv_free(m);
}

static motion_t *motion(lv_obj_t *o, int ms, lv_timer_cb_t tick, lv_event_cb_t draw)
{
    motion_t *m = lv_malloc_zeroed(sizeof(*m));
    LV_ASSERT_MALLOC(m);
    lv_obj_set_user_data(o, m);
    m->timer = lv_timer_create(tick, ms, o);
    lv_obj_add_event_cb(o, motion_gone, LV_EVENT_DELETE, m);
    lv_obj_add_event_cb(o, draw, LV_EVENT_DRAW_MAIN, m);
    return m;
}

static lv_obj_t *plain(lv_obj_t *parent, int w, int h)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_size(o, w, h);
    lv_obj_remove_flag(o, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    return o;
}

// --- the wave

static void wave_draw(lv_event_t *e)
{
    const motion_t *m = lv_event_get_user_data(e);
    const ui_theme_t *t = ui_theme();
    const uint32_t *colors = m->own ? m->colors : m->speaking ? t->speak : t->listen;
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target_obj(e), &o);
    const int w = lv_area_get_width(&o), h = lv_area_get_height(&o), cx = o.x1 + w / 2, cy = o.y1 + h / 2;
    const float level = m->level / 100.0f, phase = m->frame * 0.55f;
    if (t->wave == UI_WAVE_LINES) {
        for (int k = 2; k >= 0; k--) {
            const uint32_t c = mix(UI_BG, colors[k], 100 - k * 25);
            const float amp = (0.05f + 0.95f * level) * (h / 2 - 4) * (1 - k * 0.25f), step = m->big ? 7 : 5;
            float px = 0, py = 0;
            for (float x = 0; x <= w; x += step) {
                const float d = (x - w / 2) / (w * 0.25f);
                const float y = sinf(x / (w * 0.055f) - phase + k * 1.1f) * amp * expf(-d * d);
                if (x > 0) line(layer, px, py, o.x1 + x, cy + y, m->big ? 4 - k / 2 : 3, c, LV_OPA_COVER);
                px = o.x1 + x;
                py = cy + y;
            }
        }
        return;
    }
    const int n = m->big ? 11 : 15, wide = m->big ? 13 : 7, gap = m->big ? 10 : 6;
    for (int k = 0; k < n; k++) {
        const float d = (k - (n - 1) / 2.0f) / (n / 2.0f);
        const float shape = (1 - 0.75f * d * d) * (0.62f + 0.38f * sinf(k * 1.9f + phase) * cosf(k * 0.7f - phase * 0.6f));
        int v = wide + (int)((h - wide) * level * shape);
        const uint32_t c = colors[k * UI_SHADES / n];
        const int x = cx - (n * (wide + gap) - gap) / 2 + k * (wide + gap);
        if (t->wave == UI_WAVE_BARS) {
            fill(layer, x, cy - v / 2, wide, v, c, LV_OPA_COVER, t->round ? wide / 2 : 0);
        } else {   // two columns of small squares
            const int s = m->big ? 9 : 5, g = m->big ? 3 : 2, rows = LV_MAX(1, v / (s + g)) | 1;
            for (int col = 0; col < 2; col++) {
                for (int r = 0; r < rows - 2 * col * (rows > 2); r++) {
                    const int cnt = rows - 2 * col * (rows > 2);
                    fill(layer, x + col * (s + g), cy - (cnt * (s + g) - g) / 2 + r * (s + g), s, s, c, LV_OPA_COVER, 0);
                }
            }
        }
    }
}

static void wave_tick(lv_timer_t *timer)
{
    lv_obj_t *o = lv_timer_get_user_data(timer);
    motion_t *m = lv_obj_get_user_data(o);
    if (!lv_obj_is_visible(o)) return;
    m->level += (m->target - m->level) / (m->target > m->level ? 2 : 3);   // up fast, down slowly
    if (abs(m->target - m->level) < 3) m->level = m->target;
    if (m->level == 0 && m->target == 0 && m->frame % 8) { m->frame++; return; }   // silence: hardly anything moves
    m->frame++;
    lv_obj_invalidate(o);
}

lv_obj_t *ui_wave_create(lv_obj_t *parent, int w, int h, bool big, bool speaking)
{
    lv_obj_t *o = plain(parent, w, h);
    motion_t *m = motion(o, FRAME_MS, wave_tick, wave_draw);
    m->big = big;
    m->speaking = speaking;
    return o;
}

void ui_wave_level(lv_obj_t *wave, int level)
{
    ((motion_t *)lv_obj_get_user_data(wave))->target = level < 0 ? 0 : level > 100 ? 100 : level;
}

void ui_wave_look(lv_obj_t *wave, ui_look_t look)
{
    motion_t *m = lv_obj_get_user_data(wave);
    m->own = look != UI_ASK;
    uint32_t stops[UI_STOPS];
    look_stops(look, stops);
    for (int i = 0; i < UI_SHADES; i++) m->colors[i] = between(stops, i * 255 / (UI_SHADES - 1));
}

// --- thinking

static void think_draw(lv_event_t *e)
{
    const motion_t *m = lv_event_get_user_data(e);
    const ui_theme_t *t = ui_theme();
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target_obj(e), &o);
    const int cx = (o.x1 + o.x2) / 2, cy = (o.y1 + o.y2) / 2;
    if (t->think == UI_THINK_DOTS) {
        for (int i = 0; i < 3; i++) {
            const int r = 12 + (int)(5 * LV_MAX(0, sinf(m->frame * 0.35f - i * 1.1f)));
            fill(layer, cx + (i - 1) * 44 - r, cy - r, 2 * r, 2 * r, t->palette[i], LV_OPA_COVER, t->round ? LV_RADIUS_CIRCLE : 0);
        }
    } else if (t->think == UI_THINK_CURSOR) {   // a bar that fills up, again and again
        const int n = 12, s = 14, g = 5, x = cx - (n * (s + g) - g) / 2;
        for (int i = 0; i < n; i++) {
            const bool on = i <= m->frame % (n + 3);
            fill(layer, x + i * (s + g), cy - s, s, 2 * s, on ? t->accent : t->off, LV_OPA_COVER, 0);
        }
    } else {
        static const uint8_t rows[] = {3, 4, 4, 3};
        #define NX(c) (cx - 114 + (c) * 76)
        #define NY(c, r) (cy + ((r) * 2 - rows[c] + 1) * 15)
        for (int pass = 0; pass < 2; pass++) {   // the lines that fire lie on top
            for (int c = 0; c < 3; c++) {
                for (int a = 0; a < rows[c]; a++) {
                    for (int b = 0; b < rows[c + 1]; b++) {
                        const bool fires = ((uint32_t)(m->frame * 7 + c * 5 + a * 3 + b * 11) * 2654435761u >> 28) < 3;
                        if (fires == (pass == 1)) {
                            line(layer, NX(c), NY(c, a), NX(c + 1), NY(c + 1, b), fires ? 3 : 1,
                                 fires ? t->listen[(a + b + c) % UI_SHADES] : mix(t->bg, t->palette[1], 40), LV_OPA_COVER);
                        }
                    }
                }
            }
        }
        for (int c = 0; c < 4; c++) {
            for (int r = 0; r < rows[c]; r++) fill(layer, NX(c) - 7, NY(c, r) - 7, 15, 15, t->palette[(c + r + m->frame / 2) % 4], LV_OPA_COVER, LV_RADIUS_CIRCLE);
        }
    }
}

static void think_tick(lv_timer_t *timer)
{
    lv_obj_t *o = lv_timer_get_user_data(timer);
    if (!lv_obj_is_visible(o)) return;
    ((motion_t *)lv_obj_get_user_data(o))->frame++;
    lv_obj_invalidate(o);
}

lv_obj_t *ui_think_create(lv_obj_t *parent)
{
    lv_obj_t *o = plain(parent, 260, 110);
    motion(o, ui_theme()->think == UI_THINK_DOTS ? 80 : ui_theme()->think == UI_THINK_NET ? 320 : 160, think_tick, think_draw);
    return o;
}

static void more_draw(lv_event_t *e)
{
    const motion_t *m = lv_event_get_user_data(e);
    const ui_theme_t *t = ui_theme();
    lv_area_t o;
    lv_obj_get_coords(lv_event_get_target_obj(e), &o);
    const int cx = (o.x1 + o.x2) / 2, cy = (o.y1 + o.y2) / 2;
    for (int i = 0; i < 3; i++) {
        const int r = 7 + (int)(4 * LV_MAX(0, sinf(m->frame * 0.35f - i * 1.1f)));
        fill(lv_event_get_layer(e), cx + (i - 1) * 32 - r, cy - r, 2 * r, 2 * r, t->palette[i], LV_OPA_COVER, t->round ? LV_RADIUS_CIRCLE : 0);
    }
}

lv_obj_t *ui_more_create(lv_obj_t *parent)
{
    lv_obj_t *o = plain(parent, 120, 40);
    motion(o, 80, think_tick, more_draw);
    return o;
}

// ------------------------------------------------------------------ The large button, the logo, symbols

#define RING 16   // around the round button

// Painted once into memory (PSRAM), 2 bytes a pixel: a gradient drawn by LVGL would cost time with every picture, and a picture in the
// flash for every colour and design would be half a megabyte
typedef struct {
    lv_image_dsc_t img;
    int size;
    ui_look_t look;
    lv_obj_t *symbol, *stop, *word;
    char says[32];   // not from the label: that one shortens it
    uint16_t px[];
} ball_t;

static uint16_t dithered(uint32_t c, int x, int y)   // 24 bits to 16 without visible steps
{
    static const uint8_t bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    const int d = bayer[y & 3][x & 3];
    const int r = LV_MIN(255, (int)(c >> 16 & 255) + d / 2), g = LV_MIN(255, (int)(c >> 8 & 255) + d / 4), b = LV_MIN(255, (int)(c & 255) + d / 2);
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}

static void ball_paint(ball_t *b)
{
    const int w = b->size + 2 * RING;
    const float r = b->size / 2.0f, slope = 90 / r;
    uint32_t stops[UI_STOPS], line[256];
    look_stops(b->look, stops);
    for (int i = 0; i < 256; i++) line[i] = between(stops, i);
    const bool glow = ui_theme()->glow;
    for (int y = 0; y < w; y++) {
        for (int x = 0; x < w; x++) {
            const float dx = x - (w - 1) / 2.0f, dy = y - (w - 1) / 2.0f, d2 = dx * dx + dy * dy;
            const int at = LV_CLAMP(0, (int)((dx + dy) * slope) + 128, 255);
            uint32_t c = line[at];
            if (d2 > (r - 1) * (r - 1)) {   // the edge, and what is around it
                const float out = sqrtf(d2) - r, left = LV_CLAMP(0.0f, 1 - out / RING, 1.0f);
                const int ring = glow ? (int)(45 * left * left) : (int)(14 * LV_CLAMP(0.0f, RING - 2 - out, 1.0f));
                c = mix(mix(UI_BG, stops[1], ring), c, (int)(100 * LV_CLAMP(0.0f, 0.5f - out, 1.0f)));
            }
            b->px[y * w + x] = c == UI_BG ? lv_color_to_u16(lv_color_hex(c)) : dithered(c, x, y);
        }
    }
}

static void ball_gone(lv_event_t *e)
{
    ball_t *b = lv_event_get_user_data(e);
    lv_image_cache_drop(&b->img);
    free(b);
}

lv_obj_t *ui_ball_create(lv_obj_t *parent, int size)
{
    const ui_theme_t *t = ui_theme();
    const int w = size + 2 * RING;
    ball_t *b = calloc(1, sizeof(*b) + (t->round ? (size_t)(w * w) * 2 : 0));
    LV_ASSERT_MALLOC(b);
    b->size = size;
    b->look = UI_LOOKS;
    lv_obj_t *o;
    if (t->round) {
        b->img = (lv_image_dsc_t){.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = (uint32_t)w, .h = (uint32_t)w,
                                             .stride = (uint32_t)w * 2},
                                  .data_size = (uint32_t)(w * w) * 2, .data = (const uint8_t *)b->px};
        o = lv_image_create(parent);
        lv_obj_set_size(o, w, w);
        lv_obj_set_style_image_recolor(o, lv_color_black(), LV_STATE_PRESSED);
        lv_obj_set_style_image_recolor_opa(o, LV_OPA_20, LV_STATE_PRESSED);
        lv_obj_set_ext_click_area(o, -RING);   // its glow is not the button: a finger there means something beside it
    } else {
        o = plain(parent, size, size);
    }
    lv_obj_set_user_data(o, b);
    lv_obj_add_event_cb(o, ball_gone, LV_EVENT_DELETE, b);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    b->symbol = lv_label_create(o);
    lv_obj_set_style_text_font(b->symbol, ui_font(40), 0);
    lv_obj_set_style_text_color(b->symbol, lv_color_hex(t->ink), 0);
    b->word = lv_label_create(o);
    lv_obj_set_style_text_font(b->word, ui_font(20), 0);
    lv_obj_set_style_text_color(b->word, lv_color_hex(t->ink), 0);
    lv_obj_set_style_text_align(b->word, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(b->word, LV_LABEL_LONG_DOT);
    lv_label_set_text(b->word, "");
    lv_obj_set_size(b->word, size * 5 / 6, lv_font_get_line_height(ui_font(20)));
    lv_obj_align(b->word, LV_ALIGN_CENTER, 0, 30);
    b->stop = plain(o, 52, 52);
    lv_obj_set_style_bg_color(b->stop, lv_color_hex(0xFFFFFF), 0);
    lv_obj_set_style_bg_opa(b->stop, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(b->stop, ui_radius(8), 0);
    lv_obj_center(b->stop);
    ui_ball_look(o, UI_ASK);
    return o;
}

static void ball_place(ball_t *b) { lv_obj_align(b->symbol, LV_ALIGN_CENTER, 0, b->says[0] ? -14 : 0); }

void ui_ball_word(lv_obj_t *ball, const char *word)
{
    ball_t *b = lv_obj_get_user_data(ball);
    if (strcmp(b->says, word) == 0) return;
    strlcpy(b->says, word, sizeof(b->says));
    lv_label_set_text(b->word, b->says);
    ball_place(b);
}

void ui_ball_look(lv_obj_t *ball, ui_look_t look)
{
    ball_t *b = lv_obj_get_user_data(ball);
    if (b->look == look) return;
    b->look = look;
    lv_label_set_text(b->symbol, ui_look_symbol(look));
    ball_place(b);
    if (look == UI_REC) lv_obj_remove_flag(b->stop, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(b->stop, LV_OBJ_FLAG_HIDDEN);
    if (!ui_theme()->round) {
        ui_accent_look(ball, look);
        return;
    }
    ball_paint(b);
    lv_image_cache_drop(&b->img);
    lv_image_set_src(ball, &b->img);
    lv_obj_invalidate(ball);
}

void ui_accent(lv_obj_t *obj)
{
    const ui_theme_t *t = ui_theme();
    lv_obj_set_style_bg_color(obj, lv_color_hex(t->accent), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    if (t->accent2) {
        lv_obj_set_style_bg_grad_color(obj, lv_color_hex(t->accent2), 0);
        lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_VER, 0);
        lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_NONE, LV_STATE_PRESSED);
    }
    lv_obj_set_style_bg_color(obj, lv_color_hex(t->accent_pressed), LV_STATE_PRESSED);
}

void ui_accent_look(lv_obj_t *obj, ui_look_t look)
{
    ui_accent(obj);
    if (look == UI_ASK) return;
    const uint32_t c = ui_look_color(look);
    lv_obj_set_style_bg_grad_dir(obj, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(c), 0);
    lv_obj_set_style_bg_color(obj, lv_color_hex(mix(0, c, 80)), LV_STATE_PRESSED);
}

lv_obj_t *ui_icon_create(lv_obj_t *parent, const char *symbol, int index, int size)
{
    const ui_theme_t *t = ui_theme();
    lv_obj_t *box = plain(parent, size, size);
    if (t->icon_box) {
        lv_obj_set_style_bg_color(box, lv_color_hex(UI_ICON(index)), 0);
        lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(box, t->round ? size * 3 / 10 : 0, 0);
    }
    lv_obj_t *l = lv_label_create(box);
    lv_obj_set_style_text_font(l, ui_font(size >= 64 ? 40 : size >= 48 ? 24 : 20), 0);
    lv_obj_set_style_text_color(l, lv_color_hex(t->icon_box ? t->ink : UI_ICON(index)), 0);
    lv_label_set_text(l, symbol);
    lv_obj_center(l);
    return box;
}
