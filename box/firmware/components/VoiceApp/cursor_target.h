#pragma once
// The computer a dictation goes to right now, shown before and while somebody speaks. Asked for only while it is shown.
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
// From a timer of the display, never waits. false = the text only goes to the dictations, or nobody knows yet
bool ct_name(char *out, size_t n);
#ifdef __cplusplus
}
#endif
