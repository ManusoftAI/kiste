#pragma once
// The computer a dictation goes to right now, shown before and while somebody speaks. Asked for only while it is shown.
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
// From a timer of the display, never waits. false = the text only goes to the dictations, or nobody knows yet
bool ct_name(char *out, size_t n);

#define CT_NAMES 6

typedef struct {
    char name[24];    // as above, but also a chosen one that is not there
    bool chosen;      // by the owner, not the one used last
    bool there;
    bool several;     // there is something to choose
    char names[CT_NAMES][24];   // the computers that are there
    int n;
} ct_target_t;

void ct_target(ct_target_t *out);
void ct_choose(const char *name);   // one of the names, "" = the one used last
#ifdef __cplusplus
}
#endif
