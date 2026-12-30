#pragma once
// Screens for what was before: the list of conversations or dictations, and one of them. LVGL only.
#include "box_ui.h"
#include "history_parse.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    char text[240], detail[80];
    bool on;                       // the one that goes on anyway
} history_row_t;

void history_list_create(lv_obj_t *screen, const char *title, ui_look_t look, void (*open)(int row));
void history_list_set(const history_row_t *rows, int n, const char *note);   // note: below the last one, or alone
// One of them. button: what can be done with it, over the whole width below the text
void history_page_create(lv_obj_t *screen, const char *when, ui_look_t look, const char *button, void (*tapped)(void));
// The last one is in sight. read: beside the question of every answer that can be heard again there is a button for it
void history_page_turns(const hp_turn_t *turns, int n, void (*read)(int turn));
void history_page_text(const char *text);
void history_page_note(const char *note);                 // instead of the text, and there is no button
void history_page_button(const char *text, bool sure);    // sure: it stands out, the next tap really does it
void history_page_second(const char *text, void (*tapped)(void));   // a second button to the left of it, which then only has half the width
void history_page_says(const char *text);                // in the place of both buttons, NULL = the buttons are back

#ifdef __cplusplus
}
#endif
