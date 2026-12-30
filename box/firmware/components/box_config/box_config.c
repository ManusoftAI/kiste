#include "box_config.h"

#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "box_lang.h"
#include "box_tune.h"
#include "cJSON.h"
#include "esp_log.h"
#include "nvs.h"
// Optional first content, written by box/build.sh from the private .env. Imported once, then only NVS counts.
#if __has_include("seed.h")
#include "seed.h"
#endif

static const char *TAG = "config";
static pthread_mutex_t s_mutex = PTHREAD_MUTEX_INITIALIZER;
static bool s_loaded;
static cfg_net_t s_nets[CFG_NETS];
// One blob, so that a server and its number are always written together. Recordings and answers wait under that number:
// it is never given to another server.
typedef struct {
    cfg_server_t srv[CFG_SERVERS];
    uint8_t id[CFG_SERVERS], active, last;   // active: the chosen one; last: highest number given so far
} book_t;
static book_t s_book;
static book_t s_first;             // what is in use. After a change a new copy takes its place and the old one stays in
static book_t *s_used = &s_first;  // memory for good: somebody may still hold a pointer to it. 1 KB, and changes are rare
static uint8_t s_place[256];       // by number: 1 + PLACE_..., 0 = never chosen. Of its own: older versions read the blob above
static char s_lang[8], s_lang_used[8];   // empty = never chosen
static char s_design[24];                // empty = never chosen
static char s_tz[48];                    // empty = no server has told yet
static int16_t s_tune[TUNES];
static uint8_t s_done_sound;
static uint8_t s_level[CFG_LEVELS];
static const struct { const char *name; uint8_t def, min; } LEVEL[CFG_LEVELS] = {{"volume", 100, 0}, {"brightness", 70, 20}};
static cfg_wg_t s_wg, s_wg_used;   // host empty = none

static bool blob_get(const char *space, const char *key, void *out, size_t n)
{
    nvs_handle_t h;
    if (nvs_open(space, NVS_READONLY, &h) != ESP_OK) return false;
    size_t len = n;
    const bool ok = nvs_get_blob(h, key, out, &len) == ESP_OK && len == n;
    nvs_close(h);
    return ok;
}

static bool blob_set(const char *key, const void *data, size_t n)
{
    nvs_handle_t h;
    if (nvs_open("kiste", NVS_READWRITE, &h) != ESP_OK) return false;
    const bool ok = nvs_set_blob(h, key, data, n) == ESP_OK && nvs_commit(h) == ESP_OK;
    nvs_close(h);
    if (!ok) ESP_LOGE(TAG, "\"%s\" not saved", key);
    return ok;
}

static bool save_servers(void) { return blob_set("servers2", &s_book, sizeof(s_book)); }
static bool save_nets(void) { return blob_set("nets", s_nets, sizeof(s_nets)); }

// ------------------------------------------------------------------ First start with this firmware

// Until 12/2026 up to five networks were kept elsewhere. That list stays: an older version needs it after a rollback.
static void import_nets(void)
{
    struct { char ssid[33], pwd[65]; } old[5];
    int n = 0;
    if (blob_get("boxwifi", "list", old, sizeof(old))) {
        for (int i = 0; i < 5; i++) {
            old[i].ssid[32] = old[i].pwd[64] = 0;
            if (!old[i].ssid[0]) continue;
            strcpy(s_nets[n].ssid, old[i].ssid);
            strcpy(s_nets[n].pwd, old[i].pwd);
            s_nets[n].flags = NET_NEW;
#ifdef SEED_HOME_SSID
            if (strcmp(old[i].ssid, SEED_HOME_SSID) == 0) s_nets[n].flags = NET_HOME;
#endif
            n++;
        }
    }
#ifdef SEED_HOTSPOT_SSID
    strlcpy(s_nets[n].ssid, SEED_HOTSPOT_SSID, sizeof(s_nets[n].ssid));
    strlcpy(s_nets[n].pwd, SEED_HOTSPOT_PASS, sizeof(s_nets[n].pwd));
    s_nets[n].flags = NET_NEW;
    n++;
#endif
    if (n) save_nets();
}

static void import_server(void)
{
#ifdef SEED_SERVER_URL
    strlcpy(s_book.srv[0].name, SEED_SERVER_NAME, sizeof(s_book.srv[0].name));
    strlcpy(s_book.srv[0].url, SEED_SERVER_URL, sizeof(s_book.srv[0].url));
    strlcpy(s_book.srv[0].token, SEED_SERVER_TOKEN, sizeof(s_book.srv[0].token));
#endif
}

static void import_wg(void)
{
#ifdef SEED_WG_CONF
    if (cfg_wg_parse(SEED_WG_CONF, &s_wg)) blob_set("wg", &s_wg, sizeof(s_wg));
#endif
}

static const struct { const char *name; int16_t def, min, max; } TUNE[TUNES] = {
#define X(name, def, min, max) {#name, def, min, max},
    BOX_TUNES(X)
#undef X
};

static int16_t tune_fit(int which, double v)   // out of range or no number: the default
{
    return v >= TUNE[which].min && v <= TUNE[which].max ? (int16_t)v : TUNE[which].def;
}

// Another number of values after an update: the defaults, until the server is reached a few seconds later
static void load_tunes(void)
{
    const bool ok = blob_get("kiste", "tunes", s_tune, sizeof(s_tune));
    for (int i = 0; i < TUNES; i++) s_tune[i] = ok ? tune_fit(i, s_tune[i]) : TUNE[i].def;
}

static void load(void)
{
    if (s_loaded) return;
    s_loaded = true;
    memset(s_nets, 0, sizeof(s_nets));
    memset(&s_book, 0, sizeof(s_book));
    memset(&s_wg, 0, sizeof(s_wg));
    if (!blob_get("kiste", "nets", s_nets, sizeof(s_nets))) {
        memset(s_nets, 0, sizeof(s_nets));
        import_nets();
    }
    if (!blob_get("kiste", "servers2", &s_book, sizeof(s_book))) {
        memset(&s_book, 0, sizeof(s_book));
        // "servers": without numbers, one version in December 2026
        if (!blob_get("kiste", "servers", s_book.srv, sizeof(s_book.srv))) {
            memset(s_book.srv, 0, sizeof(s_book.srv));
            import_server();
        }
        for (int i = 0; i < CFG_SERVERS && s_book.srv[i].url[0]; i++) s_book.id[i] = ++s_book.last;
        if (s_book.last) save_servers();
    }
    if (!blob_get("kiste", "wg", &s_wg, sizeof(s_wg))) {
        memset(&s_wg, 0, sizeof(s_wg));
        import_wg();
    }
    if (!blob_get("kiste", "places", s_place, sizeof(s_place))) memset(s_place, 0, sizeof(s_place));
    if (!blob_get("kiste", "lang", s_lang, sizeof(s_lang)) || s_lang[sizeof(s_lang) - 1] || !lang_known(s_lang)) {
        memset(s_lang, 0, sizeof(s_lang));
#ifdef SEED_LANG
        if (lang_known(SEED_LANG)) strlcpy(s_lang, SEED_LANG, sizeof(s_lang));
        if (s_lang[0]) blob_set("lang", s_lang, sizeof(s_lang));
#endif
    }
    strcpy(s_lang_used, s_lang);
    if (!blob_get("kiste", "tz", s_tz, sizeof(s_tz)) || s_tz[sizeof(s_tz) - 1]) memset(s_tz, 0, sizeof(s_tz));
    if (!blob_get("kiste", "design", s_design, sizeof(s_design)) || s_design[sizeof(s_design) - 1]) memset(s_design, 0, sizeof(s_design));
    if (!blob_get("kiste", "done_sound", &s_done_sound, sizeof(s_done_sound))) s_done_sound = 0;
    for (int i = 0; i < CFG_LEVELS; i++) {
        if (!blob_get("kiste", LEVEL[i].name, &s_level[i], 1) || s_level[i] < LEVEL[i].min || s_level[i] > 100) s_level[i] = LEVEL[i].def;
    }
    load_tunes();
    s_used = &s_first;
    *s_used = s_book;
    s_wg_used = s_wg;
}

static void lock(void)
{
    pthread_mutex_lock(&s_mutex);
    load();
}

static void unlock(void) { pthread_mutex_unlock(&s_mutex); }

// ------------------------------------------------------------------ Wi-Fi networks

static void plain(const char *in, char *out, size_t n)
{
    size_t j = 0;
    for (; *in && j + 1 < n; in++) {
        if (isalnum((unsigned char)*in)) out[j++] = (char)tolower((unsigned char)*in);
    }
    out[j] = 0;
}

static int find_exact(const char *ssid)
{
    for (int i = 0; ssid && ssid[0] && i < CFG_NETS; i++) {
        if (strcmp(s_nets[i].ssid, ssid) == 0) return i;
    }
    return -1;
}

static int find(const char *ssid)
{
    int i = find_exact(ssid);
    if (i >= 0 || !ssid) return i;
    char want[33], name[33];
    plain(ssid, want, sizeof(want));
    if (strlen(want) < 4) return -1;   // names of other scripts or emoji would all be the same
    for (i = 0; i < CFG_NETS; i++) {
        plain(s_nets[i].ssid, name, sizeof(name));
        if (s_nets[i].pwd[0] && strcmp(name, want) == 0) return i;   // never join an open one on a guess
    }
    return -1;
}

static void to_front(int at)
{
    const cfg_net_t e = s_nets[at];
    memmove(&s_nets[1], &s_nets[0], sizeof(cfg_net_t) * at);
    s_nets[0] = e;
}

static int free_slot(void)   // the last one is the one unused for the longest time
{
    int i = 0;
    while (i < CFG_NETS - 1 && s_nets[i].ssid[0]) i++;
    return i;
}

bool cfg_net_find(const char *ssid, cfg_net_t *out)
{
    lock();
    const int i = find(ssid);
    if (i >= 0 && out) *out = s_nets[i];
    unlock();
    return i >= 0;
}

int cfg_net_flags(const char *ssid)
{
    cfg_net_t n;
    return cfg_net_find(ssid, &n) ? n.flags : NET_NEW;
}

void cfg_net_used(const char *ssid, const char *pwd)
{
    if (!ssid || !ssid[0]) return;
    lock();
    int i = find_exact(ssid);
    if (i < 0 && (i = find(ssid)) >= 0 && strcmp(s_nets[i].pwd, pwd) != 0) i = -1;   // only a similar name
    if (i != 0 || strcmp(s_nets[0].pwd, pwd) != 0 || strcmp(s_nets[0].ssid, ssid) != 0) {   // spare the flash
        if (i < 0) {
            i = free_slot();
            memset(&s_nets[i], 0, sizeof(s_nets[i]));
            s_nets[i].flags = NET_NEW;
        }
        strlcpy(s_nets[i].ssid, ssid, sizeof(s_nets[i].ssid));
        strlcpy(s_nets[i].pwd, pwd, sizeof(s_nets[i].pwd));
        to_front(i);
        save_nets();
        ESP_LOGI(TAG, "network \"%s\" remembered", ssid);
    }
    unlock();
}

bool cfg_net_set(const char *ssid, const char *pwd, int flags)
{
    if (!ssid || !ssid[0]) return false;
    lock();
    int i = find_exact(ssid);
    if (i < 0) {
        i = free_slot();
        memset(&s_nets[i], 0, sizeof(s_nets[i]));
        strlcpy(s_nets[i].ssid, ssid, sizeof(s_nets[i].ssid));
    }
    if (pwd) strlcpy(s_nets[i].pwd, pwd, sizeof(s_nets[i].pwd));
    s_nets[i].flags = (uint8_t)flags;
    const bool ok = save_nets();
    unlock();
    return ok;
}

bool cfg_net_rename(const char *from, const char *to)
{
    lock();
    const int i = find_exact(from);
    bool ok = i >= 0 && to[0] && find_exact(to) < 0;
    if (ok) {
        strlcpy(s_nets[i].ssid, to, sizeof(s_nets[i].ssid));
        ok = save_nets();
    }
    unlock();
    return ok;
}

void cfg_net_forget(const char *ssid)
{
    lock();
    const int i = find_exact(ssid);
    if (i >= 0) {
        memmove(&s_nets[i], &s_nets[i + 1], sizeof(cfg_net_t) * (CFG_NETS - 1 - i));
        memset(&s_nets[CFG_NETS - 1], 0, sizeof(cfg_net_t));
        save_nets();
        ESP_LOGI(TAG, "network \"%s\" forgotten", ssid);
    }
    unlock();
}

int cfg_net_list(cfg_net_t *out, int max)
{
    lock();
    int n = 0;
    while (n < max && n < CFG_NETS && s_nets[n].ssid[0]) {
        out[n] = s_nets[n];
        n++;
    }
    unlock();
    return n;
}

// ------------------------------------------------------------------ Servers

static int active(const book_t *b)   // position
{
    for (int i = 0; i < CFG_SERVERS; i++) {
        if (b->srv[i].url[0] && b->id[i] == b->active) return i;
    }
    return 0;
}

static int active_id(const book_t *b)
{
    const int id = b->id[active(b)];
    return id ? id : 1;
}

const cfg_server_t *cfg_server(void)
{
    lock();
    const cfg_server_t *s = &s_used->srv[active(s_used)];
    unlock();
    return s;
}

const cfg_server_t *cfg_server_home(void)
{
    lock();
    const cfg_server_t *s = &s_used->srv[0];
    unlock();
    return s;
}

int cfg_server_id(void)
{
    lock();
    const int id = active_id(s_used);
    unlock();
    return id;
}

static bool servers_differ(void)
{
    return memcmp(s_book.srv, s_used->srv, sizeof(s_book.srv)) || memcmp(s_book.id, s_used->id, sizeof(s_book.id));
}

int cfg_servers_next_id(void)
{
    lock();
    const int id = servers_differ() ? active_id(&s_book) : 0;
    unlock();
    return id;
}

bool cfg_servers_apply(void)
{
    lock();
    book_t *b = servers_differ() ? malloc(sizeof(*b)) : NULL;
    if (b) {
        *b = s_book;
        s_used = b;
    }
    unlock();
    return b != NULL;
}

const cfg_server_t *cfg_server_at(int index, int *id)
{
    lock();
    const cfg_server_t *s = index >= 0 && index < CFG_SERVERS && s_used->srv[index].url[0] ? &s_used->srv[index] : NULL;
    if (s && id) *id = s_used->id[index];
    unlock();
    return s;
}

bool cfg_server_use(int id)
{
    lock();
    bool ok = false;
    for (int i = 0; i < CFG_SERVERS; i++) ok = ok || (s_used->srv[i].url[0] && s_used->id[i] == id);
    if (ok) {
        s_used->active = s_book.active = (uint8_t)id;
        save_servers();   // not saved: still the right one until the next start
    }
    unlock();
    return ok;
}

int cfg_server_place(int id)
{
    if (id < 1 || id > 255) return PLACE_OTHER;
    char url[sizeof(s_book.srv[0].url)] = "";
    lock();
    const int chosen = s_place[id];
    for (int i = 0; i < CFG_SERVERS; i++) {
        if (s_book.id[i] == id) strlcpy(url, s_book.srv[i].url, sizeof(url));
    }
    unlock();
    if (chosen > 0 && chosen <= PLACES) return chosen - 1;
    return url[0] && cfg_behind_tunnel(url) ? PLACE_HOME : PLACE_OTHER;
}

bool cfg_server_set_place(int id, int place)
{
    if (id < 1 || id > 255 || place < 0 || place >= PLACES) return false;
    lock();
    bool ok = true;
    if (s_place[id] != place + 1) {
        s_place[id] = (uint8_t)(place + 1);
        ok = blob_set("places", s_place, sizeof(s_place));
    }
    unlock();
    return ok;
}

int cfg_server_stored_id(int index)
{
    lock();
    const int id = index >= 0 && index < CFG_SERVERS && s_book.srv[index].url[0] ? s_book.id[index] : 0;
    unlock();
    return id;
}

static int servers(void)
{
    int n = 0;
    while (n < CFG_SERVERS && s_book.srv[n].url[0]) n++;
    return n;
}

int cfg_server_list(cfg_server_t *out, int max)
{
    lock();
    int n = servers();
    if (n > max) n = max;
    memcpy(out, s_book.srv, sizeof(*out) * n);
    unlock();
    return n;
}

bool cfg_server_set(int index, const cfg_server_t *s)
{
    lock();
    bool ok = index >= 0 && index < CFG_SERVERS && index <= servers() && s->url[0];
    if (ok) {
        if (index == servers()) s_book.id[index] = ++s_book.last;
        s_book.srv[index] = *s;
        ok = save_servers();
    }
    unlock();
    return ok;
}

bool cfg_server_remove(int index)
{
    lock();
    bool ok = index >= 0 && index < servers();
    if (ok) {
        memmove(&s_book.srv[index], &s_book.srv[index + 1], sizeof(s_book.srv[0]) * (CFG_SERVERS - 1 - index));
        memset(&s_book.srv[CFG_SERVERS - 1], 0, sizeof(s_book.srv[0]));
        memmove(&s_book.id[index], &s_book.id[index + 1], CFG_SERVERS - 1 - index);
        s_book.id[CFG_SERVERS - 1] = 0;
        ok = save_servers();
    }
    unlock();
    return ok;
}

// ------------------------------------------------------------------ WireGuard

static bool is_key(const char *s)   // 32 bytes in base64
{
    if (strlen(s) != 44 || s[43] != '=') return false;
    for (int i = 0; i < 43; i++) {
        if (!isalnum((unsigned char)s[i]) && s[i] != '+' && s[i] != '/') return false;
    }
    return true;
}

static bool ip4(const char *s, uint32_t *ip, int *bits)   // "a.b.c.d" or "a.b.c.d/n"
{
    unsigned a, b, c, d, n = 32;
    int end = 0;
    if (sscanf(s, "%3u.%3u.%3u.%3u%n", &a, &b, &c, &d, &end) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return false;
    if (s[end] == '/') {
        int more = 0;
        if (sscanf(s + end, "/%2u%n", &n, &more) != 1 || n > 32) return false;
        end += more;
    }
    if (s[end]) return false;
    *ip = a << 24 | b << 16 | c << 8 | d;
    *bits = (int)n;
    return true;
}

static void ip4_text(uint32_t ip, char out[16])
{
    snprintf(out, 16, "%u.%u.%u.%u", (unsigned)(ip >> 24), (unsigned)(ip >> 16 & 255), (unsigned)(ip >> 8 & 255),
             (unsigned)(ip & 255));
}

// First IPv4 of a list "192.168.1.0/24, 0.0.0.0/0, fd36::/64" that is a real network
static bool first_ip4(char *list, uint32_t *ip, int *bits)
{
    char *rest = NULL;
    for (char *t = strtok_r(list, ", \t", &rest); t; t = strtok_r(NULL, ", \t", &rest)) {
        if (ip4(t, ip, bits) && *bits > 0) return true;
    }
    return false;
}

bool cfg_wg_parse(const char *conf, cfg_wg_t *out)
{
    memset(out, 0, sizeof(*out));
    uint32_t addr = 0, net = 0;
    int addr_bits = 0, net_bits = 0;
    bool peer = false, second = false;
    while (*conf) {
        char line[400];
        const size_t len = strcspn(conf, "\r\n");
        const size_t n = len < sizeof(line) - 1 ? len : sizeof(line) - 1;
        memcpy(line, conf, n);
        line[n] = 0;
        conf += len;
        conf += strspn(conf, "\r\n");
        line[strcspn(line, "#")] = 0;
        if (strcasestr(line, "[peer]")) {
            second = peer;   // more than one: the first counts
            peer = true;
            continue;
        }
        char *v = strchr(line, '=');
        if (!v || second) continue;
        *v++ = 0;
        v += strspn(v, " \t");
        for (size_t k = strlen(v); k && isspace((unsigned char)v[k - 1]); k--) v[k - 1] = 0;
        char *name = line + strspn(line, " \t");
        name[strcspn(name, " \t")] = 0;
        if (strcasecmp(name, "PrivateKey") == 0) {
            strlcpy(out->key, v, sizeof(out->key));
            if (!is_key(v)) return false;
        } else if (strcasecmp(name, "PublicKey") == 0) {
            strlcpy(out->peer, v, sizeof(out->peer));
            if (!is_key(v)) return false;
        } else if (strcasecmp(name, "PresharedKey") == 0) {
            strlcpy(out->psk, v, sizeof(out->psk));
            if (!is_key(v)) return false;
        } else if (strcasecmp(name, "Endpoint") == 0) {
            char *colon = strrchr(v, ':');
            const int port = colon ? atoi(colon + 1) : 0;
            if (port < 1 || port > 65535 || v[0] == '[' || colon == v || colon - v >= (int)sizeof(out->host)) return false;
            memcpy(out->host, v, colon - v);
            out->port = (uint16_t)port;
        } else if (strcasecmp(name, "Address") == 0) {
            if (!first_ip4(v, &addr, &addr_bits)) return false;
        } else if (strcasecmp(name, "AllowedIPs") == 0) {
            first_ip4(v, &net, &net_bits);
        }
    }
    if (!out->key[0] || !out->peer[0] || !out->host[0] || !addr) return false;
    if (!net_bits) {   // "everything": the box only wants to reach the network of its own address
        net = addr;
        net_bits = addr_bits < 32 ? addr_bits : 24;
    }
    const uint32_t mask = 0xFFFFFFFFu << (32 - net_bits);
    ip4_text(addr, out->addr);
    ip4_text(net & mask, out->net);
    ip4_text(mask, out->mask);
    return true;
}

const cfg_wg_t *cfg_wg(void)
{
    lock();
    unlock();
    return s_wg_used.host[0] ? &s_wg_used : NULL;
}

bool cfg_wg_stored(cfg_wg_t *out)
{
    lock();
    const bool ok = s_wg.host[0];
    if (ok && out) *out = s_wg;
    unlock();
    return ok;
}

bool cfg_wg_set(const cfg_wg_t *wg)
{
    lock();
    if (wg) s_wg = *wg;
    else memset(&s_wg, 0, sizeof(s_wg));
    const bool ok = blob_set("wg", &s_wg, sizeof(s_wg));
    unlock();
    return ok;
}

bool cfg_behind_tunnel(const char *url)
{
    char host[81] = "";
    sscanf(url, "http://%80[^:/]", host);
    const size_t n = strlen(host);
    if (n > 6 && strcasecmp(host + n - 6, ".local") == 0) return false;
    uint32_t ip, net, mask;
    int bits;
    if (!ip4(host, &ip, &bits)) return true;   // some other name: only known at home, as a rule
    const cfg_wg_t *wg = cfg_wg();
    return wg && ip4(wg->net, &net, &bits) && ip4(wg->mask, &mask, &bits) && (ip & mask) == (net & mask);
}

const char *cfg_lang(void)
{
    lock();
    unlock();
    return s_lang_used[0] ? s_lang_used : "en";
}

bool cfg_lang_stored(char out[8])
{
    lock();
    strcpy(out, s_lang);
    unlock();
    return out[0];
}

bool cfg_lang_set(const char *code)
{
    if (!code || !lang_known(code)) return false;
    lock();
    memset(s_lang, 0, sizeof(s_lang));
    strlcpy(s_lang, code, sizeof(s_lang));
    const bool ok = blob_set("lang", s_lang, sizeof(s_lang));
    unlock();
    return ok;
}

int cfg_tune(int which)
{
    lock();
    const int v = s_tune[which];
    unlock();
    return v;
}

bool cfg_tunes_set(const cJSON *config)
{
    if (!cJSON_IsObject(config)) return false;   // a server from before this: what is stored stays
    int16_t now[TUNES];
    for (int i = 0; i < TUNES; i++) {
        const cJSON *v = cJSON_GetObjectItem(config, TUNE[i].name);
        now[i] = cJSON_IsNumber(v) ? tune_fit(i, v->valuedouble) : TUNE[i].def;
    }
    lock();
    const bool changed = memcmp(now, s_tune, sizeof(now)) != 0;   // written only then
    if (changed) {
        memcpy(s_tune, now, sizeof(now));
        blob_set("tunes", s_tune, sizeof(s_tune));
    }
    unlock();
    for (int i = 0; changed && i < TUNES; i++) {
        if (now[i] != TUNE[i].def) ESP_LOGI(TAG, "from the server: %s = %d", TUNE[i].name, now[i]);
    }
    return changed;
}

void cfg_screen_times(int *dim, int *dark, int *sleep)
{
    *sleep = cfg_tune(TUNE_sleep_after);
    *dark = cfg_tune(TUNE_dark_after);
    *dim = cfg_tune(TUNE_dim_after);
    if (*dark > *sleep) *dark = *sleep;
    if (*dim > *dark) *dim = *dark;
}

const char *cfg_tz(void)
{
    lock();
    unlock();
    return s_tz[0] ? s_tz : "CET-1CEST,M3.5.0,M10.5.0/3";
}

bool cfg_tz_set(const char *rule)
{
    const size_t n = rule ? strlen(rule) : 0;
    if (n < 4 || n >= sizeof(s_tz) || strspn(rule, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789<>+-,./:") != n) return false;
    lock();
    bool ok = true;
    if (strcmp(s_tz, rule) != 0) {   // asked for every 15 minutes, written once
        memset(s_tz, 0, sizeof(s_tz));
        strlcpy(s_tz, rule, sizeof(s_tz));
        ok = blob_set("tz", s_tz, sizeof(s_tz));
    }
    unlock();
    return ok;
}

const char *cfg_design(void)
{
    lock();
    unlock();
    return s_design;
}

bool cfg_design_set(const char *id)
{
    if (!id || strlen(id) >= sizeof(s_design)) return false;
    lock();
    memset(s_design, 0, sizeof(s_design));
    strlcpy(s_design, id, sizeof(s_design));
    const bool ok = blob_set("design", s_design, sizeof(s_design));
    unlock();
    return ok;
}

bool cfg_done_sound(void)
{
    lock();
    const bool on = s_done_sound;
    unlock();
    return on;
}

bool cfg_done_sound_set(bool on)
{
    lock();
    s_done_sound = on;
    const bool ok = blob_set("done_sound", &s_done_sound, sizeof(s_done_sound));
    unlock();
    return ok;
}

int cfg_level(int which)
{
    lock();
    const int v = s_level[which];
    unlock();
    return v;
}

bool cfg_level_set(int which, int percent)
{
    if (percent < LEVEL[which].min || percent > 100) return false;
    lock();
    bool ok = true;
    if (s_level[which] != percent) {
        s_level[which] = (uint8_t)percent;
        ok = blob_set(LEVEL[which].name, &s_level[which], 1);
    }
    unlock();
    return ok;
}

bool cfg_empty(void)
{
    lock();
    const bool empty = !s_nets[0].ssid[0] && !s_book.srv[0].url[0];
    unlock();
    return empty;
}

bool cfg_restart_needed(void)
{
    lock();
    const bool differs = memcmp(&s_wg, &s_wg_used, sizeof(s_wg_used)) ||
                         strcmp(s_lang[0] ? s_lang : "en", s_lang_used[0] ? s_lang_used : "en") != 0;
    unlock();
    return differs;
}
