#include "tiles_view.h"

#include <string.h>
#include "box_ui.h"

#define PER_PAGE 4
#define ON_START 1   // the first tile is on the start page and not repeated behind it
#define MAX_TILES 12
#define MAX_PAGES (MAX_TILES / PER_PAGE)

static home_tile_t s_tile[MAX_TILES];
static int s_n, s_page;
static lv_obj_t *s_pages[MAX_PAGES], *s_status[MAX_TILES], *s_icon[MAX_TILES], *s_dots, *s_dot[MAX_PAGES + 1];

bool tiles_add(const home_tile_t *tile)
{
    if (s_n >= MAX_TILES) return false;
    s_tile[s_n++] = *tile;
    return true;
}

const home_tile_t *tiles_first(void) { return s_n ? &s_tile[0] : NULL; }

int tiles_pages(void) { return s_n > ON_START ? (s_n - ON_START + PER_PAGE - 1) / PER_PAGE : 0; }

static void clicked(lv_event_t *e)
{
    const home_tile_t *t = lv_event_get_user_data(e);
    t->open(t->arg);
}

static lv_obj_t *text(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *s)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_label_set_text(l, s);
    return l;
}

void tiles_create(lv_obj_t *parent)
{
    memset(s_pages, 0, sizeof(s_pages));   // drawn anew after a change of the design
    for (int i = ON_START; i < s_n; i++) {
        const int at = i - ON_START;
        lv_obj_t **page = &s_pages[at / PER_PAGE];
        if (!*page) {
            *page = lv_obj_create(parent);
            lv_obj_remove_style_all(*page);
            lv_obj_set_size(*page, 480, 480);
            lv_obj_remove_flag(*page, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
            lv_obj_add_flag(*page, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_t *b = lv_obj_create(*page);
        lv_obj_set_pos(b, 24 + at % 2 * 222, 66 + at % PER_PAGE / 2 * 201);
        lv_obj_set_size(b, 210, 189);
        ui_card(b, 28);
        lv_obj_add_flag(b, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(b, lv_color_hex(UI_PRESSED), LV_STATE_PRESSED);
        lv_obj_add_event_cb(b, clicked, LV_EVENT_CLICKED, &s_tile[i]);
        lv_obj_t *icon = ui_icon_create(b, s_tile[i].symbol, i + 1, 48);
        lv_obj_align(icon, LV_ALIGN_TOP_LEFT, 20, 18);
        s_icon[i] = lv_obj_get_child(icon, 0);
        lv_obj_align(text(b, ui_font(28), UI_FG, s_tile[i].title), LV_ALIGN_TOP_LEFT, 20, 76);
        s_status[i] = text(b, ui_font(16), UI_DIM, "");
        lv_obj_set_size(s_status[i], 172, 2 * lv_font_get_line_height(ui_font(16)));
        lv_label_set_long_mode(s_status[i], LV_LABEL_LONG_DOT);
        lv_obj_align(s_status[i], LV_ALIGN_TOP_LEFT, 20, 122);
    }
    // Which page is this? One dot each, the start page included
    s_dots = lv_obj_create(parent);
    lv_obj_remove_style_all(s_dots);
    lv_obj_set_size(s_dots, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_dots, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(s_dots, 8, 0);
    lv_obj_align(s_dots, LV_ALIGN_BOTTOM_MID, 0, -8);
    lv_obj_remove_flag(s_dots, (lv_obj_flag_t)(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    for (int i = 0; i <= tiles_pages(); i++) {
        s_dot[i] = lv_obj_create(s_dots);
        lv_obj_remove_style_all(s_dot[i]);
        lv_obj_set_size(s_dot[i], 7, 7);
        lv_obj_set_style_radius(s_dot[i], ui_radius(LV_RADIUS_CIRCLE), 0);
        lv_obj_set_style_bg_opa(s_dot[i], LV_OPA_COVER, 0);
    }
    if (!tiles_pages()) lv_obj_add_flag(s_dots, LV_OBJ_FLAG_HIDDEN);
    tiles_show(0);
}

void tiles_show(int page)
{
    s_page = page;
    for (int i = 0; i < tiles_pages(); i++) {
        if (i + 1 == page) lv_obj_remove_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
        else lv_obj_add_flag(s_pages[i], LV_OBJ_FLAG_HIDDEN);
    }
    for (int i = 0; i <= tiles_pages(); i++) {
        lv_obj_set_style_bg_color(s_dot[i], lv_color_hex(i == page ? UI_FG : UI_OFF), 0);
    }
    tiles_tick();
}

void tiles_tick(void)
{
    if (!s_page) return;
    for (int i = ON_START + (s_page - 1) * PER_PAGE; i < s_n && i < ON_START + s_page * PER_PAGE; i++) {
        char line[96] = "";
        if (s_tile[i].status) s_tile[i].status(line, sizeof(line));
        if (strcmp(lv_label_get_text(s_status[i]), line) != 0) lv_label_set_text(s_status[i], line);
        const char *icon = s_tile[i].icon ? s_tile[i].icon() : NULL;
        if (icon && strcmp(lv_label_get_text(s_icon[i]), icon) != 0) lv_label_set_text(s_icon[i], icon);
    }
}
