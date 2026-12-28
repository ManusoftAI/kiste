#pragma once
// The designs of the box. A design is one file in box_ui/themes: colours, shapes, font, how the voice moves, and the
// background. All screens take these values, none has colours of its own. Your own design: copy a file there, change it
// and add it to the list in ui_theme.c. See it on the PC with tests/view/view.sh. Without building anything: a text file
// on the microSD, see docs/designs.md.
#include <stdbool.h>
#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { UI_HOME_BALL, UI_HOME_TILES, UI_HOME_CLOCK } ui_home_t;     // one large round button, tiles with the quota, a large clock
typedef enum { UI_WAVE_BARS, UI_WAVE_BLOCKS, UI_WAVE_LINES } ui_wave_kind_t;
typedef enum { UI_THINK_DOTS, UI_THINK_CURSOR, UI_THINK_NET } ui_think_kind_t;
typedef enum { UI_DECO_NONE, UI_DECO_SCANLINES, UI_DECO_STARS } ui_deco_t;

#define UI_SHADES 5
#define UI_STOPS 4

// What becomes of what is said. Each has its colour and its symbol, the same in the app for the computer. UI_REC: a meeting is being recorded, red
typedef enum { UI_ASK, UI_DICTATION, UI_MEETING, UI_KIDS, UI_REC, UI_LOOKS } ui_look_t;

typedef struct {
    const char *id;                  // is saved, never change it
    const char *name;                // English; other languages in box_config/lang
    // colours
    uint32_t bg, card, pressed;      // ground, cards on it, card while the finger is on it
    uint32_t fg, dim, off;           // text, less important text, switched off
    uint32_t accent, accent_pressed; // the button to talk, the dot in the logo
    uint32_t accent2;                // the button runs from accent to this, 0 = one colour; not used with "look"
    uint32_t look[UI_REC][UI_STOPS]; // the round button for each ui_look_t, from the upper left to the lower right. All 0: accent, and for the others palette
    uint32_t ink;                    // on top of accent and palette
    uint32_t ok, bad, warn;
    uint32_t ring[2];                // the two quotas; must look different from bad
    uint32_t palette[4];             // symbols, one after the other
    uint32_t listen[UI_SHADES], speak[UI_SHADES];   // the wave, from left to right
    uint32_t logo;                   // word and texts of the idle picture. That one is always black: has to be a light colour
    // shapes
    bool round;                      // false = every corner is square
    uint8_t border;                  // line around cards, 0 = none
    uint32_t line;                   // its colour
    bool icon_box;                   // symbols on a coloured square instead of coloured symbols
    ui_home_t home;
    ui_wave_kind_t wave;
    ui_think_kind_t think;
    ui_deco_t deco;
    bool commands;                   // "> talk_" instead of "Talk"
    const lv_font_t *font[6];        // 16, 20, 24, 28, 40, 88 (only digits, for the clock)
    bool glow;                       // the round button glows instead of having a dark ring
} ui_theme_t;

const ui_theme_t *ui_theme(void);              // the one in use
void ui_theme_use(const char *id);             // unknown or NULL = the first
const ui_theme_t *ui_theme_at(int i);          // all there are, NULL = no more
// Adds a design from a text (JSON, docs/designs.md). NULL = fine, otherwise what is wrong with it. Only before the first
// screen is drawn; the designs stay for good.
const char *ui_theme_add(const char *json);
const lv_font_t *ui_font(int size);            // 16, 20, 24, 28, 40 or 88

#define UI_BG      (ui_theme()->bg)
#define UI_CARD    (ui_theme()->card)
#define UI_PRESSED (ui_theme()->pressed)
#define UI_FG      (ui_theme()->fg)
#define UI_DIM     (ui_theme()->dim)
#define UI_OFF     (ui_theme()->off)
#define UI_ACCENT  (ui_theme()->accent)
#define UI_INK     (ui_theme()->ink)
#define UI_OK      (ui_theme()->ok)
#define UI_BAD     (ui_theme()->bad)
#define UI_WARN    (ui_theme()->warn)
#define UI_ICON(i) (ui_theme()->palette[(i) % 4])

#ifdef __cplusplus
}
#endif
