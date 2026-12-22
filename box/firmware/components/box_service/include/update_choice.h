#pragma once
// Whether to load the firmware that the server offers. Tests: tests/box
#include <stdbool.h>
#include <string.h>

typedef enum { UPDATE_NONE, UPDATE_LOAD, UPDATE_FAILED_BEFORE } update_choice_t;

// failed: the version the bootloader went back from because it did not start properly, NULL if there is none. Loading it
// again every 15 minutes would never end. asked: somebody wants it now (POST /ota), then it gets another chance.
static inline update_choice_t update_choose(const char *running, const char *offered, const char *failed, bool asked)
{
    if (!offered[0] || strcmp(offered, running) == 0) return UPDATE_NONE;
    if (failed && !asked && strcmp(offered, failed) == 0) return UPDATE_FAILED_BEFORE;
    return UPDATE_LOAD;
}

// When to look again, in seconds. A server that is just starting must not wait for a quarter of an hour.
static inline int update_look_again_s(bool reached) { return reached ? 15 * 60 : 60; }
