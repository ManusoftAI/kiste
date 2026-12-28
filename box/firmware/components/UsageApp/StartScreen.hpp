#pragma once
// Start screen: clock, quota widget, voice, settings. Behind it pages with large tiles.
#include "systems/phone/esp_brookesia_phone.hpp"
#include "box_ui.h"

namespace esp_brookesia::apps {

// A large tile on the pages behind the start page, before start_screen_begin. status: see tiles_view.h, may be null
void start_screen_add_tile(const char *symbol, const char *title, systems::base::App *app, void (*status)(char *, size_t),
                           const char *(*icon)(void) = nullptr);   // icon: changing symbol, green
// Before start_screen_begin, too. wish is called just before the app is opened: record at once or show the list, and which list.
void start_screen_set_meeting(systems::base::App *app, void (*wish)(bool record));
void start_screen_set_lists(systems::base::App *app, void (*wish)(ui_look_t look));
void start_screen_pick(ui_look_t look);   // as if tapped at the switch, under the LVGL lock
// Call after installing the apps, under the LVGL lock.
void start_screen_begin(systems::phone::Phone *phone, systems::base::App *voice, systems::base::App *usage,
                        systems::base::App *settings);
void start_screen_open(systems::base::App *app);   // shortly after the start, under the LVGL lock

} // namespace esp_brookesia::apps
