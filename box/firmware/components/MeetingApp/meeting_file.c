// Meeting on the microSD, see meeting_file.h. Ogg: RFC 3533, Opus in Ogg: RFC 7845
#include "meeting_file.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef ESP_PLATFORM
#include "esp_attr.h"
#else
#define EXT_RAM_NOINIT_ATTR
#endif

#ifndef MF_ROOT   // the tests on the PC (tests/box) use a folder of their own
#define MF_ROOT "/sdcard"
#endif
#define MF_DIR MF_ROOT "/kiste/meetings"
#define PAGE_PACKETS (1000 / MF_PACKET_MS)       // one page each second
#define SYNC_PAGES 5                             // FAT only enters the size on sync: a crash costs at most this many seconds
#define GRANULES (48000 / 1000 * MF_PACKET_MS)   // Ogg Opus always counts in 48 kHz
#define PRE_SKIP 312                             // 6.5 ms the encoder looks ahead

static char s_dir[80];
static volatile bool s_open;        // s_dir is being recorded
static FILE *s_f;
static uint32_t s_packets;          // of the whole meeting
static uint32_t s_seq, s_serial;    // of the piece
static uint64_t s_granule;
static int s_piece, s_unsynced;

// The page being filled
static uint8_t s_lace[255];
static int s_laces, s_in_page;
static EXT_RAM_NOINIT_ATTR uint8_t s_body[PAGE_PACKETS * 256];   // internal memory is scarce
static size_t s_len;

static uint32_t crc(uint32_t c, const uint8_t *p, size_t n)
{
    while (n--) {
        c ^= (uint32_t)*p++ << 24;
        for (int k = 0; k < 8; k++) c = c & 0x80000000u ? c << 1 ^ 0x04c11db7u : c << 1;
    }
    return c;
}

static void put(uint8_t *p, uint64_t v, int bytes)   // little endian
{
    for (int i = 0; i < bytes; i++) p[i] = (uint8_t)(v >> 8 * i);
}

static bool page(int flags)   // 2 = first, 4 = last page of the piece
{
    uint8_t h[27] = "OggS";
    h[5] = (uint8_t)flags;
    put(h + 6, s_granule, 8);
    put(h + 14, s_serial, 4);
    put(h + 18, s_seq++, 4);
    h[26] = (uint8_t)s_laces;
    put(h + 22, crc(crc(crc(0, h, sizeof(h)), s_lace, (size_t)s_laces), s_body, s_len), 4);
    const bool ok = fwrite(h, 1, sizeof(h), s_f) == sizeof(h) &&
                    fwrite(s_lace, 1, (size_t)s_laces, s_f) == (size_t)s_laces && fwrite(s_body, 1, s_len, s_f) == s_len;
    s_laces = s_in_page = 0;
    s_len = 0;
    return ok;
}

static void add(const uint8_t *data, size_t len)
{
    memcpy(s_body + s_len, data, len);
    s_len += len;
    for (size_t left = len;; left -= 255) {
        s_lace[s_laces++] = left < 255 ? (uint8_t)left : 255;
        if (left < 255) break;
    }
}

static bool sync_file(FILE *f) { return fflush(f) == 0 && fsync(fileno(f)) == 0; }

static bool close_piece(void)
{
    if (!s_f) return true;
    bool ok = page(4);   // may be empty: it only says that the piece is complete
    ok = sync_file(s_f) && ok;
    ok = fclose(s_f) == 0 && ok;
    s_f = NULL;
    return ok;
}

static bool open_piece(void)
{
    char p[96];
    snprintf(p, sizeof(p), "%s/%03d.opus", s_dir, s_piece++);
    s_f = fopen(p, "wb");
    if (!s_f) return false;
    s_serial = s_serial * 1103515245u + 12345u;
    s_seq = 0;
    s_granule = 0;
    s_laces = s_in_page = s_unsynced = 0;
    s_len = 0;
    uint8_t head[19] = "OpusHead";
    head[8] = 1;    // version
    head[9] = 1;    // mono
    put(head + 10, PRE_SKIP, 2);
    put(head + 12, MF_RATE, 4);
    add(head, sizeof(head));
    if (!page(2)) return false;
    uint8_t tags[8 + 4 + 5 + 4] = "OpusTags";
    put(tags + 8, 5, 4);
    memcpy(tags + 12, "kiste", 5);
    add(tags, sizeof(tags));
    return page(0) && sync_file(s_f);
}

static bool write_text(const char *dir, const char *name, const char *text)
{
    char p[96];
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    FILE *f = fopen(p, "w");
    if (!f) return false;
    const bool ok = fputs(text, f) >= 0 && sync_file(f);
    return fclose(f) == 0 && ok;
}

bool mf_begin(const char *id, int64_t started_at, int server)
{
    mkdir(MF_ROOT "/kiste", 0775);
    mkdir(MF_DIR, 0775);
    snprintf(s_dir, sizeof(s_dir), MF_DIR "/%s", id);
    s_open = true;   // before the folder can be seen by mf_todo
    if (mkdir(s_dir, 0775) != 0) {   // also if it is there already: never write over a meeting
        s_open = false;
        return false;
    }
    s_packets = 0;
    s_piece = 0;
    s_serial = (uint32_t)started_at;
    char meta[96];
    snprintf(meta, sizeof(meta), "{\"t\":%lld,\"srv\":%d,\"piece_s\":%d}\n", (long long)started_at, server,
             MF_PIECE_PACKETS / (1000 / MF_PACKET_MS));
    s_open = write_text(s_dir, "meta.json", meta) && open_piece();
    return s_open;
}

bool mf_packet(const uint8_t *data, size_t len)
{
    if (!s_f || len > MF_MAX_PACKET) return false;
    if (s_packets && s_packets % MF_PIECE_PACKETS == 0 && (!close_piece() || !open_piece())) return false;
    // no room in the page (much larger packets than expected)
    if ((s_laces + len / 255 + 1 > sizeof(s_lace) || s_len + len > sizeof(s_body)) && !page(0)) return false;
    add(data, len);
    s_packets++;
    s_granule += GRANULES;
    if (++s_in_page < PAGE_PACKETS) return true;
    if (!page(0)) return false;
    if (++s_unsynced < SYNC_PAGES) return true;
    s_unsynced = 0;
    return sync_file(s_f);
}

bool mf_end(const char *why)
{
    const bool ok = close_piece();
    char text[64];
    snprintf(text, sizeof(text), "{\"ms\":%lu,\"why\":\"%s\"}\n", (unsigned long)s_packets * MF_PACKET_MS, why);
    const bool end = write_text(s_dir, "end.json", text);
    s_open = false;
    return end && ok;
}

uint32_t mf_packets(void) { return s_packets; }

// ------------------------------------------------------------------ sending

static long number_in(const char *dir, const char *name, const char *key, long otherwise)
{
    char p[112], text[128] = "";
    snprintf(p, sizeof(p), "%s/%s", dir, name);
    FILE *f = fopen(p, "r");
    if (!f) return otherwise;
    const size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    const char *at = strstr(text, key);
    return at ? strtol(at + strlen(key), NULL, 10) : otherwise;
}

static bool exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

// The files in their order; how many have arrived is in the file "sent", -1 = all of them
static bool next_file(const char *dir, mf_file_t *out)
{
    out->n = (int)number_in(dir, "sent", "n=", 0);
    if (out->n < 0) return false;
    if (out->n == 0) {
        strcpy(out->name, "meta.json");
    } else {
        snprintf(out->name, sizeof(out->name), "%03d.opus", out->n - 1);
        snprintf(out->path, sizeof(out->path), "%s/%s", dir, out->name);
        if (!exists(out->path)) strcpy(out->name, "end.json");
    }
    snprintf(out->path, sizeof(out->path), "%s/%s", dir, out->name);
    // It broke off (battery empty, crash): the server has to know that nothing more comes
    return exists(out->path) || (out->n && write_text(dir, "end.json", "{\"why\":\"broken\"}\n"));
}

// The next folder of a meeting for this server, but never the one being recorded
static const char *next_dir(DIR *d, int server, char *dir, size_t n)
{
    for (const struct dirent *e; d && (e = readdir(d));) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof(((mf_file_t *)0)->id)) continue;
        snprintf(dir, n, MF_DIR "/%.39s", e->d_name);
        if ((s_open && strcmp(dir, s_dir) == 0) || number_in(dir, "meta.json", "\"srv\":", -1) != server) continue;
        return e->d_name;
    }
    return NULL;
}

bool mf_todo(int server, mf_file_t *out)
{
    DIR *d = opendir(MF_DIR);
    bool found = false;
    char dir[80];
    for (const char *id; !found && (id = next_dir(d, server, dir, sizeof(dir)));) {
        strcpy(out->id, id);
        found = next_file(dir, out);
    }
    if (d) closedir(d);
    return found;
}

int mf_list(int server, mf_card_t *out, int max)
{
    DIR *d = opendir(MF_DIR);
    int n = 0;
    char dir[80];
    for (const char *id; n < max && (id = next_dir(d, server, dir, sizeof(dir)));) {
        mf_card_t *c = &out[n++];
        strcpy(c->id, id);
        c->t = number_in(dir, "meta.json", "\"t\":", 0);
        c->seconds = (int)((number_in(dir, "end.json", "\"ms\":", 0) + 500) / 1000);
        c->sent = number_in(dir, "sent", "n=", 0) == -1;
    }
    if (d) closedir(d);
    return n;
}

bool mf_delete(const char *id)
{
    char dir[80], p[112];
    if (!id[0] || strchr(id, '/') || strchr(id, '.') || strlen(id) >= sizeof(((mf_file_t *)0)->id)) return false;
    snprintf(dir, sizeof(dir), MF_DIR "/%s", id);
    if ((s_open && strcmp(dir, s_dir) == 0) || number_in(dir, "sent", "n=", 0) != -1) return false;
    bool ok = true;
    for (int k = 0; k < 1000; k++) {
        snprintf(p, sizeof(p), "%s/%03d.opus", dir, k);
        if (!exists(p)) break;
        ok = unlink(p) == 0 && ok;
    }
    if (!ok) return false;
    // "sent" last: if the power goes in between, it is still known that nothing here is missing on the server
    static const char *const REST[] = {"end.json", "meta.json", "sent"};
    for (int k = 0; k < 3; k++) {
        snprintf(p, sizeof(p), "%s/%s", dir, REST[k]);
        unlink(p);
    }
    return rmdir(dir) == 0;
}

bool mf_sent(const mf_file_t *f)
{
    char dir[80], text[16];
    snprintf(dir, sizeof(dir), MF_DIR "/%s", f->id);
    snprintf(text, sizeof(text), "n=%d\n", strcmp(f->name, "end.json") == 0 ? -1 : f->n + 1);
    return write_text(dir, "sent", text);
}
