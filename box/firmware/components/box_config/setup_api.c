#include "setup_api.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "box_config.h"
#include "box_lang.h"

static const char *str(const cJSON *req, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, key);
    return cJSON_IsString(v) ? v->valuestring : NULL;
}

static int num(const cJSON *req, const char *key)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(req, key);
    return cJSON_IsNumber(v) ? v->valueint : -1;
}

static const char *const PLACE_NAMES[PLACES] = {"other", "home", "work", "cloud"};

cJSON *setup_state(void)
{
    cJSON *root = cJSON_CreateObject();
    cJSON *nets = cJSON_AddArrayToObject(root, "nets");
    cfg_net_t *n = calloc(CFG_NETS, sizeof(*n));
    const int count = n ? cfg_net_list(n, CFG_NETS) : 0;
    for (int i = 0; i < count; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ssid", n[i].ssid);
        cJSON_AddBoolToObject(o, "secret", n[i].pwd[0]);
        cJSON_AddBoolToObject(o, "tunnel", n[i].flags & NET_TUNNEL);
        cJSON_AddBoolToObject(o, "home", n[i].flags & NET_HOME);
        cJSON_AddItemToArray(nets, o);
    }
    free(n);
    cJSON_AddNumberToObject(root, "nets_max", CFG_NETS);
    cJSON *list = cJSON_AddArrayToObject(root, "servers");
    cfg_server_t *s = calloc(CFG_SERVERS, sizeof(*s));
    const int ns = s ? cfg_server_list(s, CFG_SERVERS) : 0;
    for (int i = 0; i < ns; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", s[i].name);
        cJSON_AddStringToObject(o, "url", s[i].url);
        cJSON_AddStringToObject(o, "place", PLACE_NAMES[cfg_server_place(cfg_server_stored_id(i))]);
        cJSON_AddBoolToObject(o, "secret", s[i].token[0]);
        cJSON_AddItemToArray(list, o);
    }
    free(s);
    cJSON_AddNumberToObject(root, "servers_max", CFG_SERVERS);
    cfg_wg_t wg;
    if (cfg_wg_stored(&wg)) {
        cJSON *o = cJSON_AddObjectToObject(root, "wg");
        cJSON_AddStringToObject(o, "host", wg.host);
        cJSON_AddStringToObject(o, "addr", wg.addr);
        cJSON_AddStringToObject(o, "net", wg.net);
    }
    char lang[8];
    if (cfg_lang_stored(lang)) cJSON_AddStringToObject(root, "lang", lang);
    cJSON *langs = cJSON_AddArrayToObject(root, "langs");
    for (int i = 0; lang_code(i); i++) cJSON_AddItemToArray(langs, cJSON_CreateString(lang_code(i)));
    cJSON_AddBoolToObject(root, "restart", cfg_restart_needed());
    return root;
}

static bool printable(const char *s)   // ends up in HTTP headers and URLs
{
    for (; *s; s++) {
        if ((unsigned char)*s <= ' ' || (unsigned char)*s >= 127) return false;
    }
    return true;
}

static const char *clean_url(const char *in, char *out, size_t n)
{
    while (isspace((unsigned char)*in)) in++;
    size_t len = strlen(in);
    while (len && (isspace((unsigned char)in[len - 1]) || in[len - 1] == '/')) len--;
    if (strncasecmp(in, "https://", 8) == 0) return "https";
    const bool scheme = strncasecmp(in, "http://", 7) == 0;
    if (scheme) in += 7, len = len > 7 ? len - 7 : 0;
    if (!len || len + 8 > n) return "url";
    memcpy(out, "http://", 7);
    memcpy(out + 7, in, len);
    out[7 + len] = 0;
    // host[:port] and nothing else
    const char *host = out + 7;
    const size_t h = strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_");
    if (!h) return "url";
    if (host[h] == ':') {
        const size_t digits = strspn(host + h + 1, "0123456789");
        const int port = atoi(host + h + 1);
        if (!digits || host[h + 1 + digits] || port < 1 || port > 65535) return "url";
    } else if (host[h]) {
        return "url";
    }
    return NULL;
}

const char *setup_server_from(const cJSON *req, char *url, size_t url_n, char *token, size_t token_n)
{
    const char *u = str(req, "url"), *t = str(req, "token");
    const char *bad = u ? clean_url(u, url, url_n) : "url";
    if (bad) return bad;
    if (!t || !t[0]) {   // not typed again: only for the address it belongs to, or it could be lured out
        cfg_server_t list[CFG_SERVERS];
        const int n = cfg_server_list(list, CFG_SERVERS), i = num(req, "index");
        if (i < 0 || i >= n || !list[i].token[0] || strcmp(list[i].url, url) != 0) return "token";
        strlcpy(token, list[i].token, token_n);
        return NULL;
    }
    if (strlen(t) >= token_n || !printable(t)) return "token";
    strlcpy(token, t, token_n);
    return NULL;
}

static const char *net_set(const cJSON *req)
{
    const char *ssid = str(req, "ssid"), *pwd = str(req, "pwd"), *old = str(req, "old");   // old: name until now
    if (!ssid || !ssid[0] || strlen(ssid) > 32) return "ssid";
    cfg_net_t *all = calloc(CFG_NETS, sizeof(*all));
    if (!all) return "save";
    const int n = cfg_net_list(all, CFG_NETS);
    bool known = false, renamed = false;
    for (int i = 0; i < n; i++) {
        known = known || strcmp(all[i].ssid, ssid) == 0;
        renamed = renamed || (old && strcmp(all[i].ssid, old) == 0);
    }
    free(all);
    renamed = renamed && strcmp(old, ssid) != 0;
    if (renamed && known) return "exists";
    known = known || renamed;
    if (!known && n >= CFG_NETS) return "full";
    const bool open = cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "open"));
    if (open) pwd = "";
    else if (pwd && !pwd[0]) pwd = NULL;   // left empty: keep the stored one
    if (!pwd && !known) return "pwd";
    if (pwd && !open && (strlen(pwd) < 8 || strlen(pwd) > 64)) return "pwd";
    if (renamed && !cfg_net_rename(old, ssid)) return "save";
    const int flags = (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "tunnel")) ? NET_TUNNEL : 0) |
                      (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(req, "home")) ? NET_HOME : 0);
    return cfg_net_set(ssid, pwd, flags) ? NULL : "save";
}

static const char *server_set(const cJSON *req)
{
    cfg_server_t s = {0};
    const char *bad = setup_server_from(req, s.url, sizeof(s.url), s.token, sizeof(s.token));
    if (bad) return bad;
    const char *name = str(req, "name");
    if (!name || !name[0] || strlen(name) >= sizeof(s.name)) return "name";
    strlcpy(s.name, name, sizeof(s.name));
    const int i = num(req, "index");
    if (i >= CFG_SERVERS) return "full";
    const char *place = str(req, "place");
    int p = 0;
    while (place && strcmp(place, PLACE_NAMES[p]) != 0) {
        if (++p == PLACES) return "request";
    }
    if (!cfg_server_set(i, &s)) return "save";
    return !place || cfg_server_set_place(cfg_server_stored_id(i), p) ? NULL : "save";
}

const char *setup_change(const cJSON *req)
{
    const char *op = str(req, "op");
    if (!op) return "request";
    if (strcmp(op, "net_set") == 0) return net_set(req);
    if (strcmp(op, "net_del") == 0) {
        if (!str(req, "ssid")) return "ssid";
        cfg_net_forget(str(req, "ssid"));
        return NULL;
    }
    if (strcmp(op, "server_set") == 0) return server_set(req);
    if (strcmp(op, "lang_set") == 0) return cfg_lang_set(str(req, "lang")) ? NULL : "save";
    if (strcmp(op, "server_del") == 0) return cfg_server_remove(num(req, "index")) ? NULL : "save";
    if (strcmp(op, "wg_set") == 0) {
        cfg_wg_t wg;
        const char *conf = str(req, "conf");
        if (!conf || !cfg_wg_parse(conf, &wg)) return "wg";
        return cfg_wg_set(&wg) ? NULL : "save";
    }
    if (strcmp(op, "wg_del") == 0) return cfg_wg_set(NULL) ? NULL : "save";
    return "request";
}

int setup_dns_reply(unsigned char *p, int len, int max, const unsigned char ip[4])
{
    if (len < 17 || (p[2] & 0x80) || p[4] || p[5] != 1) return 0;   // a query with exactly one question
    int q = 12;
    while (q < len && p[q]) {
        if (p[q] > 63) return 0;
        q += p[q] + 1;
    }
    q += 5;   // zero, type, class
    if (q > len) return 0;
    const bool a = p[q - 4] == 0 && p[q - 3] == 1;
    if (q + 16 > max) return 0;
    p[2] = 0x84 | (p[2] & 1);
    p[3] = 0x80;
    p[6] = 0;
    p[7] = a;   // AAAA and others: no such record, so that the phone does not wait
    memset(p + 8, 0, 4);
    if (!a) return q;
    static const unsigned char answer[] = {0xC0, 12, 0, 1, 0, 1, 0, 0, 0, 10, 0, 4};
    memcpy(p + q, answer, 12);
    memcpy(p + q + 12, ip, 4);
    return q + 16;
}

char *setup_usb_byte(setup_usb_t *u, char c)
{
    if (c == '\n' || c == '\r') {
        u->line[u->n] = 0;
        const bool ours = !u->too_long && strncmp(u->line, "KISTE {", 7) == 0;
        u->n = 0;
        u->too_long = false;
        return ours ? u->line + 6 : NULL;
    }
    if (u->n + 1 < sizeof(u->line)) u->line[u->n++] = c;
    else u->too_long = true;   // the rest of it as well, half a request is none
    return NULL;
}

bool setup_equal(const char *a, const char *b)
{
    const size_t n = strlen(b);
    if (strlen(a) != n) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < n; i++) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

bool setup_let_in(const char *sent, const char *code, bool own_wifi, int *wrong)
{
    if (!sent) return false;
    if (own_wifi) return true;
    if (*wrong < SETUP_MAX_WRONG && code[0] && setup_equal(sent, code)) return true;
    if (sent[0] && strcmp(sent, "-") != 0) (*wrong)++;   // "-": the page only asks whether a code is needed
    return false;
}

bool setup_own_wifi(uint32_t peer, uint32_t sta)
{
    unsigned char p[4], s[4];
    memcpy(p, &peer, 4);
    memcpy(s, &sta, 4);
    if (s[0] == 192 && s[1] == 168 && s[2] == 4) return false;   // the other network has the same addresses: code
    return p[0] == 192 && p[1] == 168 && p[2] == 4;
}
