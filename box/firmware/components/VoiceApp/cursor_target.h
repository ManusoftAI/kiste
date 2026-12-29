#pragma once
// The computer a dictation goes to right now, shown before and while somebody speaks. Asked for only while it is shown.
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
// From a timer of the display, never waits. false = the text only goes to the dictations, or nobody knows yet
bool ct_name(char *out, size_t n);

typedef struct {
    char name[24];    // as above, but also a chosen one that is not there
    bool chosen;      // by the owner, not the one used last
    bool there;
    bool several;     // there is something to choose
} ct_target_t;

void ct_target(ct_target_t *out);
void ct_next(void);   // the next one: the one used last, then every computer
#ifdef __cplusplus
}
#endif
