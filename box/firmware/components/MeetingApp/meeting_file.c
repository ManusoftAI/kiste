// Meeting on the microSD, see meeting_file.h. Ogg: RFC 3533, Opus in Ogg: RFC 7845
#include "meeting_file.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef MF_ROOT   // the tests on the PC (tests/box) use a folder of their own
#define MF_ROOT "/sdcard"
#endif
#define MF_DIR MF_ROOT "/kiste/meetings"
#define PAGE_PACKETS (1000 / MF_PACKET_MS)       // one page each second
#define SYNC_PAGES 5                             // FAT only enters the size on sync: a crash costs at most this many seconds
#define GRANULES (48000 / 1000 * MF_PACKET_MS)   // Ogg Opus always counts in 48 kHz
#define PRE_SKIP 312                             // 6.5 ms the encoder looks ahead

static char s_dir[80];
static FILE *s_f;
static uint32_t s_packets;          // of the whole meeting
static uint32_t s_seq, s_serial;    // of the piece
static uint64_t s_granule;
static int s_piece, s_unsynced;

// The page being filled
static uint8_t s_lace[255];
static int s_laces, s_in_page;
static uint8_t s_body[PAGE_PACKETS * 256];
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

static bool write_text(const char *name, const char *text)
{
    char p[96];
    snprintf(p, sizeof(p), "%s/%s", s_dir, name);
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
    if (mkdir(s_dir, 0775) != 0) return false;   // also if it is there already: never write over a meeting
    s_packets = 0;
    s_piece = 0;
    s_serial = (uint32_t)started_at;
    char meta[96];
    snprintf(meta, sizeof(meta), "{\"t\":%lld,\"srv\":%d,\"piece_s\":%d}\n", (long long)started_at, server,
             MF_PIECE_PACKETS / (1000 / MF_PACKET_MS));
    return write_text("meta.json", meta) && open_piece();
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
    return write_text("end.json", text) && ok;
}

uint32_t mf_packets(void) { return s_packets; }
