// Meetings on the microSD (meeting_file.c): the pages are read back by the rules of Ogg.
// test_meeting <packets> <id>: write the Opus packets of a file (2 bytes length each) as a meeting, to listen to it
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include "meeting_file.h"
#include "meeting_list.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)
#define ROOT "sdcard/kiste/meetings/"

static uint32_t crc(const uint8_t *p, size_t n)
{
    uint32_t c = 0;
    for (size_t i = 0; i < n; i++) {
        c ^= (uint32_t)(i >= 22 && i < 26 ? 0 : p[i]) << 24;   // its own field counts as 0
        for (int k = 0; k < 8; k++) c = c >> 31 ? c << 1 ^ 0x04c11db7u : c << 1;
    }
    return c;
}
static uint64_t num(const uint8_t *p, int n) { uint64_t v = 0; while (n--) v = v << 8 | p[n]; return v; }

typedef struct { int packets, wrong; bool head, ended, broken; uint64_t granule; uint32_t serial; } piece_t;

// The packets are numbered in their first bytes: from = expected number of the first one
static piece_t read_piece(const char *id, int n, int from)
{
    static uint8_t d[4 << 20];
    char p[160];
    snprintf(p, sizeof(p), ROOT "%s/%03d.opus", id, n);
    piece_t r = {0};
    FILE *f = fopen(p, "rb");
    if (!f) { r.broken = true; return r; }
    const size_t len = fread(d, 1, sizeof(d), f);
    fclose(f);
    static uint8_t pkt[4096];
    size_t have = 0;
    int all = 0;
    uint32_t seq = 0;
    for (size_t at = 0; at < len;) {
        const uint8_t *h = d + at;
        if (len - at < 27 || memcmp(h, "OggS", 4) != 0) { r.broken = true; break; }
        size_t body = 0;
        for (int i = 0; i < h[26]; i++) body += h[27 + i];
        const size_t size = 27u + h[26] + body;
        if (size > len - at) { r.broken = true; break; }
        CHECK(num(h + 22, 4) == crc(h, size));
        CHECK(num(h + 18, 4) == seq++);
        CHECK((h[5] & 2) == (at == 0 ? 2 : 0) && !r.ended);
        r.serial = (uint32_t)num(h + 14, 4);
        const uint8_t *b = h + 27 + h[26];
        for (int i = 0; i < h[26]; i++) {
            memcpy(pkt + have, b, h[27 + i]);
            b += h[27 + i];
            have += h[27 + i];
            if (h[27 + i] == 255) continue;
            if (all == 0) r.head = have == 19 && memcmp(pkt, "OpusHead\1\1", 10) == 0 && num(pkt + 12, 4) == MF_RATE;
            else if (all == 1) r.head = r.head && memcmp(pkt, "OpusTags", 8) == 0;
            else if (num(pkt, 4) != (uint64_t)(from + r.packets++)) r.wrong++;
            all++;
            have = 0;
        }
        r.granule = num(h + 6, 8);
        r.ended = h[5] & 4;
        at += size;
    }
    CHECK(r.granule == (uint64_t)r.packets * 960);
    return r;
}

static bool push(int number, size_t len)
{
    uint8_t p[MF_MAX_PACKET];
    memset(p, 0x5a, sizeof(p));
    for (int i = 0; i < 4; i++) p[i] = (uint8_t)(number >> 8 * i);
    return mf_packet(p, len);
}

static bool has(const char *id, const char *name, const char *want)
{
    char p[160], text[160] = "";
    snprintf(p, sizeof(p), ROOT "%s/%s", id, name);
    FILE *f = fopen(p, "r");
    if (!f) return false;
    (void)!fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    return strstr(text, want) != NULL;
}

static void test_list(void)   // "long" is sent, "now" is not, "being" is being recorded
{
    static mf_card_t card[ML_MAX];
    static ml_item_t server[ML_MAX], out[ML_MAX];
    CHECK(mf_list(9, card, ML_MAX) == 0);
    CHECK(mf_list(2, card, ML_MAX) == 1 && !strcmp(card[0].id, "long") && card[0].t == 1798000000 && card[0].seconds == 7202 && card[0].sent);
    CHECK(mf_begin("being", 1798000500, 2) && mf_list(2, card, ML_MAX) == 1 && !mf_delete("being") && mf_end("stopped"));
    CHECK(mf_list(2, card, 1) == 1 && mf_list(2, card, ML_MAX) == 2);

    CHECK(ml_parse("", server, ML_MAX) == -1 && ml_parse("{\"error\":\"x\"}", server, ML_MAX) == -1);
    CHECK(ml_parse("{\"meetings\":[]}", server, ML_MAX) == 0);
    const int n = ml_parse("{\"meetings\":[{\"id\":\"other\",\"t\":1798000900,\"s\":60,\"state\":\"names\",\"days\":2,\"title\":\"Größe\",\"done\":true},"
                           "{\"id\":\"long\",\"t\":1798000000,\"s\":7202,\"state\":\"writing\",\"days\":7,\"done\":false},{\"id\":5},"
                           "{\"id\":\"0123456789012345678901234567890123456789\"},{\"id\":\"odd\",\"state\":\"filed\"}]}", server, ML_MAX);
    CHECK(n == 3 && server[0].state == ML_NAMES && server[0].days == 2 && server[0].done && !server[1].done);
    CHECK(server[2].state == ML_READY && server[2].days == -1 && !strcmp(server[0].title, "Größe") && !server[1].title[0]);
    char big[300] = "{\"meetings\":[{\"id\":\"x\",\"title\":\"a";
    for (int i = 0; i < 60; i++) strcat(big, "ö");
    strcat(big, "\"}]}");
    static ml_item_t cut[1];
    CHECK(ml_parse(big, cut, 1) == 1 && strlen(cut[0].title) == 95 && !strcmp(cut[0].title + 93, "ö"));
    int m = ml_merge(card, 2, server, n, "", out, ML_MAX);
    CHECK(m == 4 && !strcmp(out[0].id, "other") && !strcmp(out[1].id, "being") && !strcmp(out[2].id, "long") && !strcmp(out[3].id, "odd"));
    CHECK(out[1].state == ML_CARD && out[2].state == ML_WRITING);
    m = ml_merge(card, 2, server, 0, "being", out, ML_MAX);   // no connection: only the card
    CHECK(m == 2 && out[0].state == ML_SENDING && out[1].state == ML_CARD);
    CHECK(ml_merge(card, 2, server, n, "", out, 2) == 2);
    static ml_item_t gone[2] = {{.id = "long", .state = ML_GONE, .done = true}, {.id = "old", .state = ML_GONE, .done = true}};
    CHECK(ml_merge(card, 2, gone, 2, "", out, ML_MAX) == 1 && !strcmp(out[0].id, "being"));   // deleted at the server

    // When the box wakes up to look: soon after a short one, later and later, and never at night
    static const ml_times_t T = {180, 22, 8}, NOON = {60, 12, 14}, NEVER = {60, 0, 0};
    CHECK(ml_alarm(&T, 0, 60, 12 * 60) == 192 && ml_alarm(&T, 0, 3600, 12 * 60) == 900 && ml_alarm(&T, 1, 3600, 12 * 60) == 300);
    CHECK(ml_alarm(&T, 7, 60, 12 * 60) == 7200 && ml_alarm(&T, 8, 60, 12 * 60) == 0 && ml_alarm(&T, -1, 60, 12 * 60) == 0);
    CHECK(ml_alarm(&T, 0, 3600, 21 * 60 + 50) == 0 && ml_alarm(&T, 0, 60, 21 * 60 + 50) == 193 - 1 && ml_alarm(&T, 0, 60, 23 * 60 + 58) == 0);
    CHECK(ml_alarm(&T, 0, 60, 7 * 60 + 58) == 192 && ml_alarm(&T, 0, 60, -1) == 192 && ml_night(&T, 0) && !ml_night(&T, 8 * 60) && !ml_night(&T, -1));
    CHECK(ml_night(&T, 22 * 60) && !ml_night(&T, 22 * 60 - 1) && ml_night(&NOON, 13 * 60) && !ml_night(&NOON, 14 * 60) && !ml_night(&NOON, 0));
    CHECK(ml_alarm(&NOON, 0, 60, 11 * 60) == 72 && !ml_night(&NEVER, 0) && !ml_night(&NEVER, 23 * 60));

    // A short one is worth staying awake for, an hour is not
    CHECK(ml_watch(0) && ml_watch(31) && ml_watch(10 * 60) && !ml_watch(20 * 60) && !ml_watch(3600));

    CHECK(ml_news(ML_READY) && ml_news(ML_NAMES) && ml_news(ML_SILENT) && !ml_news(ML_GONE) && !ml_news(ML_WRITING) && !ml_news(ML_FAILED));

    CHECK(!mf_delete("being") && !mf_delete("") && !mf_delete("..") && !mf_delete("a/b") && !mf_delete("missing"));
    CHECK(read_piece("being", 0, 0).head && mf_delete("long") && access(ROOT "long", F_OK) != 0);
    CHECK(mf_list(2, card, ML_MAX) == 1 && !strcmp(card[0].id, "being"));
}

int main(int argc, char **argv)
{
    char dir[] = "/tmp/kiste-meeting-XXXXXX";
    if (argc == 3) {
        FILE *f = fopen(argv[1], "rb");
        mkdir("sdcard", 0775);
        if (!f || !mf_begin(argv[2], 1, 1)) return 1;
        uint8_t l[2], p[MF_MAX_PACKET];
        while (fread(l, 1, 2, f) == 2) {
            const size_t n = l[0] | l[1] << 8;
            if (n > sizeof(p) || fread(p, 1, n, f) != n || !mf_packet(p, n)) return 1;
        }
        return mf_end("test") ? 0 : 1;
    }
    if (!mkdtemp(dir) || chdir(dir) != 0) return 2;
    mkdir("sdcard", 0775);

    // Two hours and a bit: 25 pieces, nothing missing, nothing twice
    const int n = 2 * 3600 * 50 + 77;
    CHECK(mf_begin("long", 1798000000, 2));
    for (int i = 0; i < n; i++) if (!push(i, 60 + (size_t)i * 7 % 90)) { CHECK(!"push"); break; }
    CHECK(mf_packets() == (uint32_t)n && mf_end("stopped"));
    int seen = 0;
    uint32_t serial = 0;
    for (int k = 0; k < 25; k++) {
        const piece_t p = read_piece("long", k, seen);
        CHECK(p.head && p.ended && !p.broken && !p.wrong && p.serial != serial);
        CHECK(p.packets == (k < 24 ? MF_PIECE_PACKETS : 77));
        serial = p.serial;
        seen += p.packets;
    }
    CHECK(seen == n && read_piece("long", 25, 0).broken);
    CHECK(has("long", "meta.json", "\"t\":1798000000,\"srv\":2,\"piece_s\":300}"));
    CHECK(has("long", "end.json", "{\"ms\":7201540,\"why\":\"stopped\"}"));

    // Every size of packet, also those that need several entries or do not fit into the page any more
    CHECK(mf_begin("sizes", 0, 1));
    for (int i = 0; i < 3000; i++) CHECK(push(i, i % 3 == 0 ? 1275 : i % 3 == 1 ? 255 : 4 + (size_t)i % 1200));
    CHECK(mf_end("stopped"));
    piece_t p = read_piece("sizes", 0, 0);
    CHECK(p.packets == 3000 && !p.wrong && p.ended && !p.broken);
    CHECK(!push(0, 100));                       // over: nothing goes in any more
    CHECK(!mf_begin("sizes", 0, 1));            // never over a meeting that is there

    // Sending: in order, only for its server, goes on after a break, and never the one being recorded
    mf_file_t f;
    CHECK(mf_todo(2, &f) && !strcmp(f.id, "long") && !strcmp(f.name, "meta.json"));
    CHECK(mf_todo(2, &f) && !strcmp(f.name, "meta.json"));   // did not arrive: the same again
    for (int k = 0; k < 27; k++) {
        char want[16];
        snprintf(want, sizeof(want), k == 0 ? "meta.json" : k == 26 ? "end.json" : "%03d.opus", k - 1);
        CHECK(mf_todo(2, &f) && !strcmp(f.name, want) && access(f.path, R_OK) == 0 && mf_sent(&f));
    }
    CHECK(!mf_todo(2, &f) && !mf_todo(3, &f));
    CHECK(read_piece("long", 24, 24 * MF_PIECE_PACKETS).packets == 77);   // still on the card
    CHECK(mf_begin("now", 5, 7) && push(0, 100) && !mf_todo(7, &f));
    CHECK(mf_end("stopped") && mf_todo(7, &f) && !strcmp(f.id, "now"));
    test_list();

    // Power gone after 63 s: everything up to the last sync is there, and it can be told that it broke off
    fflush(NULL);
    if (fork() == 0) {
        bool ok = mf_begin("crash", 5, 1);
        for (int i = 0; i < 63 * 50; i++) ok = push(i, 100) && ok;
        _exit(ok ? 0 : 1);
    }
    CHECK(wait(NULL) > 0);
    p = read_piece("crash", 0, 0);
    CHECK(p.packets >= 60 * 50 && !p.wrong && p.head && !p.ended);
    CHECK(has("crash", "meta.json", "\"t\":5") && !has("crash", "end.json", ""));
    for (int k = 0; k < 20 && mf_todo(1, &f); k++) mf_sent(&f);   // "sizes" and this one
    CHECK(!mf_todo(1, &f) && has("crash", "end.json", "broken") && has("crash", "sent", "n=-1"));

    // Card full: it says so, and what fits stays readable
    signal(SIGXFSZ, SIG_IGN);
    CHECK(mf_begin("full", 5, 1));
    struct rlimit was, tight;
    getrlimit(RLIMIT_FSIZE, &was);
    tight = was;
    tight.rlim_cur = 100000;
    setrlimit(RLIMIT_FSIZE, &tight);
    int i = 0;
    while (i < 5000 && push(i, 100)) i++;
    CHECK(i > 700 && i < 1300 && !mf_end("card"));
    setrlimit(RLIMIT_FSIZE, &was);
    p = read_piece("full", 0, 0);
    CHECK(p.packets > 700 && !p.wrong && p.head);
    CHECK(has("full", "end.json", "card"));

    char cmd[80];
    snprintf(cmd, sizeof(cmd), "rm -r -- '%s'", dir);
    if (system(cmd) != 0) return 2;
    printf(s_fail ? "meeting: %d FAILED\n" : "meeting: all good\n", s_fail);
    return s_fail != 0;
}
