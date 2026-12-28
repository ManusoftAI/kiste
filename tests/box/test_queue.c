// Queue of recordings (rec_queue.c) on a folder instead of the microSD
#include "sim.h"
#include <assert.h>
static void writer_step(void);
#undef xTaskNotifyGive
#define xTaskNotifyGive(t) writer_step()
static bool s_open_ok = true;   // false: too many files open, card busy
#define fopen(path, mode) (s_open_ok ? fopen(path, mode) : NULL)
static bool s_read_only;        // a worn out card: reading works, deleting does not
#define unlink(path) (s_read_only ? -1 : unlink(path))
#include "../../box/firmware/components/VoiceApp/rec_queue.c"
#undef unlink
static bool s_card_ok = true;
static void writer_step(void) { if (s_card_ok) drain(s_rec_f); }

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)
#define ID(n) "00000000-0000-4000-8000-00000000000" #n
static int16_t s_buf[RQ_RATE];
static void rec(const char *id, int64_t t, int secs)
{
    rq_item_t m = {.recorded_at = t, .cut_heard = 3, .mode = 2};
    strcpy(m.id, id);
    strcpy(m.cut, "cut-" "id");
    strcpy(m.about, "meetings:0123456789012345678901234567890123456789");
    CHECK(rq_rec_begin(&m));
    for (int s = 0; s < secs; s++) {
        for (int i = 0; i < RQ_RATE; i++) s_buf[i] = (int16_t)(s * 7 + i);
        CHECK(rq_rec_push(s_buf, RQ_RATE));
    }
}
static void put(const char *name, size_t n)
{
    char p[120];
    snprintf(p, sizeof(p), RQ_DIR "/%s", name);
    FILE *f = fopen(p, "w");
    for (size_t i = 0; i < n; i++) fputc(0, f);
    fclose(f);
}
static bool exists(const char *name) { char p[120]; snprintf(p, sizeof(p), RQ_DIR "/%s", name); return access(p, F_OK) == 0; }

int main(void)
{
    sim_reset();
    rq_item_t it;
    CHECK(!rq_rec_begin(&(rq_item_t){.id = ID(9)}));   // before rq_init: only RAM
    rq_init();
    CHECK(rq_count() == 0 && !rq_open_oldest(&it));

    // longer than the 16 s ring buffer, content and header are right
    rec(ID(1), 2000, 40);
    CHECK(exists(ID(1) ".part") && rq_rec_end(true) && rq_count() == 1 && !exists(ID(1) ".part"));
    CHECK(rq_open(ID(1), &it) && it.samples == 40 * RQ_RATE && it.recorded_at == 2000 && it.cut_heard == 3 && it.mode == 2 && !strcmp(it.cut, "cut-id"));
    CHECK(!strcmp(it.about, "meetings:0123456789012345678901234567890123456789"));
    static int16_t got[RQ_RATE];
    bool same = true;
    for (int s = 0; s < 40; s++) {
        CHECK(rq_read(got, sizeof(got)) == sizeof(got));
        for (int i = 0; i < RQ_RATE; i++) same = same && got[i] == (int16_t)(s * 7 + i);
    }
    CHECK(same && rq_read(got, 2) == 0);
    rq_close();
    uint8_t h[44];
    uint32_t data;
    FILE *f = fopen(RQ_DIR "/" ID(1) ".wav", "r");
    CHECK(f && fread(h, 1, 44, f) == 44);
    fclose(f);
    memcpy(&data, h + 40, 4);
    CHECK(memcmp(h, "RIFF", 4) == 0 && data == 40u * RQ_RATE * 2);

    // oldest first, by time of recording
    rec(ID(2), 1000, 1);
    CHECK(rq_rec_end(true) && rq_count() == 2);
    CHECK(rq_open_oldest(&it) && strcmp(it.id, ID(2)) == 0);
    rq_close();
    rq_remove(ID(2));
    CHECK(rq_count() == 1 && !exists(ID(2) ".wav") && !exists(ID(2) ".json"));

    // verworfen
    rec(ID(3), 3000, 1);
    CHECK(!rq_rec_end(false) && rq_count() == 1 && !exists(ID(3) ".part"));

    // The card hangs for longer than the buffer: report an error, leave nothing half done
    rec(ID(4), 4000, 1);
    s_card_ok = false;
    int i = 0;
    while (i < 30 && rq_rec_push(s_buf, RQ_RATE)) i++;
    CHECK(i >= 14 && i <= 16);
    s_card_ok = true;
    CHECK(!rq_rec_end(true) && rq_count() == 1 && !exists(ID(4) ".wav"));

    // It fails in a long recording: what is on it counts if that is more than in RAM. If not, RAM has everything
    for (int secs = 40; secs >= 10; secs -= 30) {
        rec(ID(4), 4000, secs);
        s_card_ok = false;
        while (rq_rec_push(s_buf, RQ_RATE)) {}
        s_card_ok = true;
        CHECK(rq_rec_rescue(20 * RQ_RATE) == (secs == 40) && !exists(ID(4) ".part") && exists(ID(4) ".wav") == (secs == 40));
        CHECK(rq_count() == (secs == 40 ? 2 : 1) && rq_open(ID(4), &it) == (secs == 40));
        if (secs == 40) CHECK(it.samples == 40 * RQ_RATE && it.recorded_at == 4000);
        rq_close();
        if (secs == 40) rq_remove(ID(4));
    }
    CHECK(!rq_rec_rescue(0) && rq_count() == 1);   // nothing was being recorded

    // Restart: rescue those that broke off, do not count files that are too short or not ours
    put(ID(5) ".part", 44 + RQ_RATE * 2);
    put(ID(6) ".part", 44 + 100);
    put("notiz.wav", 1000);
    s_count = -1;
    rq_init();
    CHECK(rq_count() == 2 && exists(ID(5) ".wav") && !exists(ID(6) ".part"));

    // Neither rescuing nor sending deletes a recording that just cannot be opened at the moment
    put(ID(6) ".part", 44 + RQ_RATE * 2);
    s_open_ok = false;
    s_count = -1;
    rq_init();
    CHECK(rq_count() == 2 && exists(ID(6) ".part"));
    s_open_ok = true;
    s_count = -1;
    rq_init();
    CHECK(rq_count() == 3 && exists(ID(6) ".wav"));
    s_open_ok = false;
    CHECK(!rq_open(ID(6), &it) && exists(ID(6) ".bad") && !exists(ID(6) ".wav") && rq_count() == 2);
    s_open_ok = true;

    // a broken file does not block the queue
    put(ID(7) ".wav", 10);
    s_count = 3;
    CHECK(!rq_open(ID(7), &it) && !exists(ID(7) ".wav") && rq_count() == 2);
    CHECK(rq_open_oldest(&it));
    rq_close();

    // save a recording from RAM afterwards
    // Every server only sees its own recordings
    rq_set_server(2);
    CHECK(rq_count() == 0 && !rq_open_oldest(&it));
    rq_item_t two = {.id = ID(0), .recorded_at = 100, .server = 2};
    CHECK(rq_save(&two, s_buf, RQ_RATE) && rq_count() == 1 && rq_open_oldest(&it) && !strcmp(it.id, ID(0)) && it.server == 2);
    rq_close();
    rq_set_server(1);
    CHECK(rq_count() == 2 && rq_open_oldest(&it) && strcmp(it.id, ID(0)) != 0);
    rq_close();
    rq_item_t m = {.id = ID(8), .recorded_at = 9000};
    CHECK(rq_save(&m, s_buf, RQ_RATE) && rq_count() == 3 && rq_open(ID(8), &it) && it.samples == RQ_RATE);
    rq_close();

    // A worn out card can only be read: every recording is sent once, not the first one over and over until the battery is empty
    s_read_only = true;
    for (int n = 3; n > 0; n--) {
        CHECK(rq_count() == n && rq_open_oldest(&it));
        rq_close();
        rq_remove(it.id);
    }
    CHECK(rq_count() == 0 && !rq_open_oldest(&it) && exists(ID(8) ".wav"));
    s_read_only = false;

    char cmd[96];
    snprintf(cmd, sizeof(cmd), "rm -r -- '%s'", S->dir);
    if (chdir("/") == 0 && strncmp(S->dir, "/tmp/kiste-", 11) == 0 && system(cmd) != 0) s_fail++;
    printf("Queue: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
