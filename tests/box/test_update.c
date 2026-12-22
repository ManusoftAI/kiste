// Which firmware the box loads (update_choice.h)
#include <stdio.h>
#include "update_choice.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

int main(void)
{
    CHECK(update_choose("1", "1", NULL, false) == UPDATE_NONE);
    CHECK(update_choose("1", "1", NULL, true) == UPDATE_NONE);
    CHECK(update_choose("1", "", NULL, true) == UPDATE_NONE);
    CHECK(update_choose("1", "2", NULL, false) == UPDATE_LOAD);
    CHECK(update_choose("2", "1", NULL, false) == UPDATE_LOAD);             // back to an older one on purpose
    // 2 did not start, the box is on 1 again and the server still offers 2
    for (int i = 0; i < 100; i++) CHECK(update_choose("1", "2", "2", false) == UPDATE_FAILED_BEFORE);
    CHECK(update_choose("1", "2", "2", true) == UPDATE_LOAD);               // asked for by hand
    CHECK(update_choose("1", "3", "2", false) == UPDATE_LOAD);              // the repaired version
    CHECK(update_choose("3", "3", "2", false) == UPDATE_NONE);
    CHECK(update_look_again_s(true) >= 10 * 60 && update_look_again_s(false) <= 60);
    printf("Updates: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
