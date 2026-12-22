// Texts of the box in the language of the user. The code holds the English text, tr() looks up the others:
//     lv_label_set_text(l, tr("Settings"));
// Every other language is one file in box_config/lang, see box_lang.c. Texts from the server come in its own language.
#pragma once
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

// The text itself if there is no translation. The result stays valid. Only literals: tests/server/test_static.py looks
// for tr("...") and checks that no language misses one and that %d and the like are the same.
const char *tr(const char *english) __attribute__((format_arg(1)));
#define N_(english) english         // only marks a text that is translated later: tr(variable)
const char *tr_day(int wday);      // 0 = "Sun"
const char *tr_month(int mon);     // 0 = "Jan"
bool lang_known(const char *code);
const char *lang_code(int i);      // all there are, NULL = no more

#ifdef __cplusplus
}
#endif
