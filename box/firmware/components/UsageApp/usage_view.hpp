#pragma once
// Quota data for other screens (start screen), from the request of the quota app.
#include <cstdint>

namespace esp_brookesia::apps {

struct UsageLimitView {
    char label[32];
    float used;        // 0..1, <0 = unknown
    float elapsed;     // share of the time 0..1, <0 = unknown
    bool blocked;
    char value[16];    // "$191" instead of percent, otherwise empty
    char of[24];       // "of $300"
    char reset[40];    // "resets in 3 h 19 min"
};

struct UsageView {
    uint32_t seq;
    bool have;
    bool loading;
    char name[32];
    int n;             // at most 2
    UsageLimitView l[2];
};

void usage_view(UsageView &v);
void usage_request_refresh(void);
void usage_server_changed(void);   // other server: forget the old values, get new ones

} // namespace esp_brookesia::apps
