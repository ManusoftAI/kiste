// Stored settings (box_config.c), the requests of the setup page (setup_api.c) and the usage text (usage_text.h)
#include "idf_stub.h"
#define SEED_HOME_SSID "Zuhause"
#define SEED_HOTSPOT_SSID "alexiphone"
#define SEED_HOTSPOT_PASS "hotspot-pw"
#define SEED_SERVER_NAME "Seed"
#define SEED_SERVER_URL "http://10.0.0.9:1"
#define SEED_SERVER_TOKEN "seed-token"
static struct { char key[24]; char data[4096]; size_t n; } s_nvs[24];
static char s_space[16];
static int s_writes;
static bool s_nvs_ok = true;
void sim_log(char l, const char *t, const char *f, ...) {}
esp_err_t nvs_open(const char *ns, int m, nvs_handle_t *h) { snprintf(s_space, sizeof(s_space), "%s", ns); *h = 1; return s_nvs_ok ? ESP_OK : ESP_FAIL; }
void nvs_close(nvs_handle_t h) {}
esp_err_t nvs_commit(nvs_handle_t h) { return ESP_OK; }
static int slot(const char *k)
{
    char key[24];
    snprintf(key, sizeof(key), "%.10s/%.10s", s_space, k);
    for (size_t i = 0; i < sizeof(s_nvs) / sizeof(s_nvs[0]); i++) {
        if (!s_nvs[i].key[0]) strcpy(s_nvs[i].key, key);
        if (strcmp(s_nvs[i].key, key) == 0) return i;
    }
    abort();
}
esp_err_t nvs_get_blob(nvs_handle_t h, const char *k, void *v, size_t *len)
{
    const int i = slot(k);
    if (!s_nvs[i].n || s_nvs[i].n > *len) return ESP_FAIL;
    memcpy(v, s_nvs[i].data, *len = s_nvs[i].n);
    return ESP_OK;
}
esp_err_t nvs_set_blob(nvs_handle_t h, const char *k, const void *v, size_t len)
{
    const int i = slot(k);
    memcpy(s_nvs[i].data, v, s_nvs[i].n = len);
    s_writes++;
    return ESP_OK;
}
#undef time
#include "../../box/firmware/components/box_config/box_config.c"
#include "../../box/firmware/components/box_config/box_lang.c"
#include "../../box/firmware/components/box_config/setup_api.c"
#include "usage_text.h"
#include "swipe.h"
#include "touch_queue.h"

static int s_fail;
#define CHECK(c) do { if (!(c)) { s_fail++; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)
static bool pw(const char *ssid, const char *want)   // want NULL = must not be known
{
    cfg_net_t n;
    const bool found = cfg_net_find(ssid, &n);
    return want ? found && strcmp(n.pwd, want) == 0 : !found;
}
static void reboot(void) { s_loaded = false; }
static void factory(void) { memset(s_nvs, 0, sizeof(s_nvs)); reboot(); }
static const char *in(int64_t s) { static char b[40]; reset_text(b, sizeof(b), 1798000000 + s, 1798000000); return b; }
#define IN(s, want) CHECK(strcmp(in(s), want) == 0)

static const char *change(const char *json)   // "" = done
{
    cJSON *j = cJSON_Parse(json);
    if (!j) abort();
    const char *r = setup_change(j);
    cJSON_Delete(j);
    return r ? r : "";
}
#define DO(json) CHECK(strcmp(change(json), "") == 0)
#define NO(json, code) CHECK(strcmp(change(json), code) == 0)
static bool shows(const char *text)
{
    cJSON *j = setup_state();
    char *s = cJSON_PrintUnformatted(j);
    const bool yes = strstr(s, text) != NULL;
    free(s);
    cJSON_Delete(j);
    return yes;
}

static void test_import(void)
{
    struct { char ssid[33], pwd[65]; } old[5] = {{"Cafe", "cafe-pass"}, {"Zuhause", "home-pass"}};
    s_nvs_ok = true;
    factory();
    strcpy(s_space, "boxwifi");
    nvs_set_blob(1, "list", old, sizeof(old));
    CHECK(pw("Cafe", "cafe-pass") && cfg_net_flags("Cafe") == NET_TUNNEL);
    CHECK(pw("Zuhause", "home-pass") && cfg_net_flags("Zuhause") == NET_HOME);
    CHECK(pw("Alex iPhone", "hotspot-pw") && cfg_net_flags("unbekannt") == NET_TUNNEL);
    CHECK(strcmp(cfg_server()->url, "http://10.0.0.9:1") == 0 && !cfg_empty());
    // Only once: afterwards what was set counts, even "nothing"
    cfg_net_forget("alexiphone");
    CHECK(cfg_server_remove(0));
    reboot();
    CHECK(pw("alexiphone", NULL) && !cfg_server()->url[0] && pw("Cafe", "cafe-pass"));
    strcpy(s_space, "boxwifi");
    char back[490];
    size_t n = sizeof(back);
    CHECK(nvs_get_blob(1, "list", back, &n) == ESP_OK && memcmp(back, old, n) == 0);   // back to an old firmware
}

static void test_nets(void)
{
    factory();
    cfg_net_forget("alexiphone");
    s_writes = 0;
    CHECK(pw("a", NULL) && pw("", NULL) && pw(NULL, NULL));
    cfg_net_used("", "x");
    cfg_net_used(NULL, "x");
    CHECK(s_writes == 0);
    char name[8], p[12];
    for (int i = 0; i < CFG_NETS; i++) {
        snprintf(name, sizeof(name), "n%d", i);
        snprintf(p, sizeof(p), "pw-%d", i);
        cfg_net_used(name, p);
    }
    CHECK(pw("n0", "pw-0") && pw("n19", "pw-19") && s_writes == CFG_NETS);
    cfg_net_used("n19", "pw-19");
    CHECK(s_writes == CFG_NETS);                            // nothing new: spare the flash
    cfg_net_used("n0", "neu");                              // to the front, password updated
    cfg_net_used("neu1", "pw");                             // full: the one not used for longest drops out
    CHECK(pw("n1", NULL) && pw("n0", "neu") && pw("n2", "pw-2") && pw("neu1", "pw"));
    reboot();
    CHECK(pw("n0", "neu") && strcmp(s_nets[0].ssid, "neu1") == 0);
    cfg_net_forget("n0");
    cfg_net_forget("gibt es nicht");
    CHECK(pw("n0", NULL) && s_nets[CFG_NETS - 1].ssid[0] == 0);
    cfg_net_forget("n2");                                   // letztes Element
    CHECK(pw("n2", NULL) && pw("n3", "pw-3"));
    char s32[33] = "", p64[65] = "";                        // largest lengths allowed
    memset(s32, 'S', 32);
    memset(p64, 'P', 64);
    cfg_net_used(s32, p64);
    reboot();
    CHECK(pw(s32, p64));
    // Similar name: finds the network, takes over the real name and keeps the switches
    CHECK(cfg_net_set("Alexs iPhone", "geheim123", NET_HOME));
    CHECK(pw("Alex’s iPhone", "geheim123"));
    cfg_net_used("Alex’s iPhone", "geheim123");
    CHECK(strcmp(s_nets[0].ssid, "Alex’s iPhone") == 0 && s_nets[0].flags == NET_HOME && find_exact("Alexs iPhone") < 0);
    cfg_net_used("ALEXS-IPHONE", "another one");            // another password = another network
    CHECK(pw("Alex’s iPhone", "geheim123") && pw("ALEXS-IPHONE", "another one"));
    cfg_net_used("Offen es Netz", "");
    CHECK(pw("Offen es Netz", "") && pw("offenesnetz", NULL));   // open ones never on suspicion
    cfg_net_used("网络一", "aaaaaaaa");
    CHECK(pw("网络二", NULL));
    s_nvs[0].n = 10;                                        // garbage in the storage
    for (int i = 0; i < 8; i++) s_nvs[i].n = s_nvs[i].n ? 10 : 0;
    reboot();
    CHECK(pw("n3", NULL));
    s_nvs_ok = false;
    reboot();
    CHECK(pw("n3", NULL) && !cfg_net_set("x", "12345678", 0));
    s_nvs_ok = true;
}

#define K1 "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA="
#define K2 "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB/+="
#define IFACE "[Interface]\nPrivateKey = " K1 "\n"
#define PEER "[Peer]\nPublicKey = " K2 "\n"

static void test_wireguard(void)
{
    cfg_wg_t w;
    // as a Fritzbox writes it, with Windows line ends
    CHECK(cfg_wg_parse("[Interface]\r\nPrivateKey = " K1 "\r\nAddress = 192.168.1.203/24,fd36::203/64\r\nDNS = 192.168.1.1\r\n\r\n"
                       "[Peer]\r\nPublicKey = " K2 "\r\nPresharedKey = " K1 "\r\nAllowedIPs = 192.168.1.0/24,0.0.0.0/0,::/0\r\n"
                       "Endpoint = abc.myfritz.net:58123\r\nPersistentKeepalive = 25", &w));
    CHECK(!strcmp(w.key, K1) && !strcmp(w.peer, K2) && !strcmp(w.psk, K1) && !strcmp(w.host, "abc.myfritz.net") && w.port == 58123);
    CHECK(!strcmp(w.addr, "192.168.1.203") && !strcmp(w.net, "192.168.1.0") && !strcmp(w.mask, "255.255.255.0"));
    // other servers: everything through the tunnel, own address /32, no PSK, comment, a second peer does not count
    CHECK(cfg_wg_parse(IFACE "address=10.8.0.5/32 # ich\n" PEER "AllowedIPs = ::/0, 0.0.0.0/0\nEndpoint=1.2.3.4:51820\n"
                       "[Peer]\nPublicKey = " K1 "\nEndpoint = 9.9.9.9:9\n", &w));
    CHECK(!strcmp(w.net, "10.8.0.0") && !w.psk[0] && !strcmp(w.host, "1.2.3.4") && !strcmp(w.peer, K2));
    CHECK(cfg_wg_parse(IFACE "Address = 10.8.0.5/24\n" PEER "AllowedIPs = 10.0.0.0/8\nEndpoint=h:1\n", &w) && !strcmp(w.mask, "255.0.0.0"));
    CHECK(!cfg_wg_parse("", &w) && !cfg_wg_parse("Hallo = Welt\n=\n==", &w));
    CHECK(!cfg_wg_parse(IFACE PEER "Endpoint = h:1\n", &w));                                       // no address
    CHECK(!cfg_wg_parse(IFACE "Address = 10.8.0.5/24\n" PEER, &w));                                // no endpoint
    CHECK(!cfg_wg_parse(IFACE "Address = 10.8.0.5/24\n" PEER "Endpoint = [fd00::1]:5\n", &w));
    CHECK(!cfg_wg_parse(IFACE "Address = 10.8.0.5/24\n" PEER "Endpoint = h:99999\n", &w));
    CHECK(!cfg_wg_parse(IFACE "Address = 10.8.0.500/24\n" PEER "Endpoint = h:1\n", &w));
    CHECK(!cfg_wg_parse("PrivateKey = kurz\nAddress = 10.8.0.5/24\n" PEER "Endpoint = h:1\n", &w));
}

static void test_page(void)
{
    factory();
    CHECK(!cfg_restart_needed());
    NO("{}", "request");
    NO("{\"op\":\"format\"}", "request");
    NO("{\"op\":\"net_set\",\"ssid\":\"\",\"pwd\":\"12345678\"}", "ssid");
    NO("{\"op\":\"net_set\",\"ssid\":\"123456789012345678901234567890123\",\"pwd\":\"12345678\"}", "ssid");
    NO("{\"op\":\"net_set\",\"ssid\":\"Haus\",\"pwd\":\"kurz\"}", "pwd");
    NO("{\"op\":\"net_set\",\"ssid\":\"Haus\"}", "pwd");
    NO("{\"op\":\"net_set\",\"ssid\":7}", "ssid");
    DO("{\"op\":\"net_set\",\"ssid\":\"Haus \\\"1\\\"\",\"pwd\":\"wlan-geheim\",\"home\":true}");
    CHECK(cfg_net_flags("Haus \"1\"") == NET_HOME && pw("Haus \"1\"", "wlan-geheim"));
    DO("{\"op\":\"net_set\",\"ssid\":\"Haus \\\"1\\\"\",\"pwd\":\"\",\"tunnel\":true}");   // empty = keep the password
    CHECK(cfg_net_flags("Haus \"1\"") == NET_TUNNEL && pw("Haus \"1\"", "wlan-geheim"));
    // Rename: the password stays, no second entry; never over another network
    DO("{\"op\":\"net_set\",\"old\":\"alexiphone\",\"ssid\":\"Alex’ iPhone\",\"pwd\":\"\",\"tunnel\":true}");
    CHECK(find_exact("alexiphone") < 0 && pw("Alex’ iPhone", "hotspot-pw") && cfg_net_flags("Alex’ iPhone") == NET_TUNNEL);
    NO("{\"op\":\"net_set\",\"old\":\"Alex’ iPhone\",\"ssid\":\"Haus \\\"1\\\"\",\"pwd\":\"\"}", "exists");
    NO("{\"op\":\"net_set\",\"old\":\"Alex’ iPhone\",\"ssid\":\"Neu\",\"pwd\":\"kurz\"}", "pwd");
    NO("{\"op\":\"net_set\",\"old\":\"gibt es nicht\",\"ssid\":\"Neu\",\"pwd\":\"\"}", "pwd");
    CHECK(pw("Alex’ iPhone", "hotspot-pw") && pw("Haus \"1\"", "wlan-geheim") && pw("Neu", NULL));
    DO("{\"op\":\"net_set\",\"ssid\":\"Gast\",\"open\":true}");
    CHECK(pw("Gast", "") && !cfg_restart_needed());         // Wi-Fi networks count at once
    char req[96];
    for (int i = 0; i < CFG_NETS - 3; i++) {                // 1 hotspot + 2 from above
        snprintf(req, sizeof(req), "{\"op\":\"net_set\",\"ssid\":\"voll%d\",\"pwd\":\"12345678\"}", i);
        DO(req);
    }
    NO("{\"op\":\"net_set\",\"ssid\":\"zu viel\",\"pwd\":\"12345678\"}", "full");   // never silently throw one away
    DO("{\"op\":\"net_del\",\"ssid\":\"voll0\"}");
    DO("{\"op\":\"net_set\",\"ssid\":\"zu viel\",\"pwd\":\"12345678\"}");

    DO("{\"op\":\"server_set\",\"index\":1,\"name\":\"Mac\",\"url\":\" mein-mac.local:10041/ \",\"token\":\"mac-geheim\"}");
    CHECK(!strcmp(s_book.srv[1].url, "http://mein-mac.local:10041") && !cfg_restart_needed());
    NO("{\"op\":\"server_set\",\"index\":3,\"name\":\"Lücke\",\"url\":\"a:1\",\"token\":\"x\"}", "save");
    NO("{\"op\":\"server_set\",\"index\":4,\"name\":\"x\",\"url\":\"a:1\",\"token\":\"x\"}", "full");
    NO("{\"op\":\"server_set\",\"index\":2,\"name\":\"x\",\"url\":\"https://a\",\"token\":\"x\"}", "https");
    static const char *bad[] = {"", "http://", "a b", "a/b", "a:0", "a:x", "a:99999", "a@b", "a\\r\\nX: y"};
    for (int i = 0; i < 9; i++) {
        snprintf(req, sizeof(req), "{\"op\":\"server_set\",\"index\":2,\"name\":\"x\",\"url\":\"%s\",\"token\":\"x\"}", bad[i]);
        NO(req, "url");
    }
    NO("{\"op\":\"server_set\",\"index\":2,\"name\":\"x\",\"url\":\"a\",\"token\":\"x\\r\\nEvil: 1\"}", "token");
    NO("{\"op\":\"server_set\",\"index\":2,\"name\":\"x\",\"url\":\"a\"}", "token");
    NO("{\"op\":\"server_set\",\"index\":2,\"name\":\"\",\"url\":\"a\",\"token\":\"x\"}", "name");
    DO("{\"op\":\"server_set\",\"index\":1,\"name\":\"Büro\",\"url\":\"http://mein-mac.local:10041\",\"token\":\"\"}");
    CHECK(!strcmp(s_book.srv[1].name, "Büro") && !strcmp(s_book.srv[1].token, "mac-geheim"));
    // The saved token never goes to another address
    NO("{\"op\":\"server_set\",\"index\":1,\"name\":\"Büro\",\"url\":\"http://boese:1\",\"token\":\"\"}", "token");
    DO("{\"op\":\"server_set\",\"index\":0,\"name\":\"Neu\",\"url\":\"b:2\",\"token\":\"t2\"}");
    // New addresses only count when the engine takes them over; whoever has an old pointer keeps the old pair
    CHECK(cfg_server_id() == 1 && !cfg_server_use(2) && !cfg_server_use(0) && cfg_server_at(1, NULL) == NULL);
    const cfg_server_t *old = cfg_server();
    CHECK(cfg_servers_next_id() == 1 && !cfg_restart_needed() && !strcmp(old->url, "http://10.0.0.9:1"));
    CHECK(cfg_servers_apply() && !cfg_servers_apply() && cfg_servers_next_id() == 0 && cfg_server() != old);
    CHECK(!strcmp(old->url, "http://10.0.0.9:1") && !strcmp(cfg_server()->token, "t2") && cfg_server_at(1, NULL));
    CHECK(!strcmp(cfg_server()->url, "http://b:2") && !cfg_restart_needed());

    int id = 0;
    CHECK(cfg_server_at(1, &id) && id == 2 && cfg_server_use(2) && !cfg_restart_needed());
    CHECK(!strcmp(cfg_server()->name, "Büro") && !strcmp(cfg_server_home()->name, "Neu"));
    reboot();
    CHECK(cfg_server_id() == 2 && !strcmp(cfg_server()->token, "mac-geheim"));   // stays chosen

    CHECK(cfg_wg() == NULL && shows("\"restart\":false"));
    NO("{\"op\":\"wg_set\",\"conf\":\"Unsinn\"}", "wg");
    DO("{\"op\":\"wg_set\",\"conf\":\"[Interface]\\nPrivateKey=" K1 "\\nAddress=10.8.0.5/24\\n[Peer]\\nPublicKey=" K2 "\\nEndpoint=h.example:5\"}");
    CHECK(cfg_wg() == NULL && cfg_restart_needed());
    CHECK(shows("h.example") && shows("mein-mac.local") && shows("Haus") && shows("\"secret\":true"));
    CHECK(!shows("geheim") && !shows(K1) && !shows(K2) && !shows("t2") && !shows("12345678"));   // never a secret
    reboot();
    CHECK(cfg_wg() && cfg_wg()->port == 5);
    CHECK(cfg_behind_tunnel("http://10.8.0.27:10041") && cfg_behind_tunnel("http://kiste.fritz.box"));
    CHECK(!cfg_behind_tunnel("http://172.20.10.3:10041") && !cfg_behind_tunnel("http://Mein-Mac.local:10041"));
    DO("{\"op\":\"wg_del\"}");
    DO("{\"op\":\"server_del\",\"index\":0}");
    CHECK(!strcmp(s_book.srv[0].name, "Büro") && !s_book.srv[1].url[0]);
    NO("{\"op\":\"server_del\",\"index\":3}", "save");
    reboot();
    CHECK(cfg_wg() == NULL && !strcmp(cfg_server()->name, "Büro") && cfg_server_id() == 2);   // the number moves along
    DO("{\"op\":\"server_set\",\"index\":1,\"name\":\"Kurz\",\"url\":\"d:4\",\"token\":\"t4\"}");
    CHECK(cfg_servers_next_id() == 2 && cfg_servers_apply() && cfg_server_use(3) && !strcmp(cfg_server()->name, "Kurz"));
    DO("{\"op\":\"server_del\",\"index\":1}");               // the one in use: go on with the first
    CHECK(cfg_server_id() == 3 && cfg_servers_next_id() == 2 && cfg_servers_apply() && cfg_server_id() == 2);
    DO("{\"op\":\"server_set\",\"index\":1,\"name\":\"Drei\",\"url\":\"c:3\",\"token\":\"t3\"}");
    DO("{\"op\":\"server_del\",\"index\":0}");
    reboot();
    CHECK(cfg_server_id() == 4 && !strcmp(cfg_server()->name, "Drei"));   // the chosen one is gone: the first, never with the old number
    CHECK(setup_equal("123456", "123456") && !setup_equal("123457", "123456") && !setup_equal("", "123456") && !setup_equal("1234567", "123456"));
}

static void test_swipe(void)
{
    CHECK(touch_kind(0, 0) == TOUCH_TAP && touch_kind(-20, 15) == TOUCH_TAP);
    CHECK(touch_kind(-40, 5) == TOUCH_LEFT && touch_kind(300, -120) == TOUCH_RIGHT && touch_kind(-60, 55) == TOUCH_LEFT);
    CHECK(touch_kind(30, 0) == TOUCH_NOTHING && touch_kind(5, 200) == TOUCH_NOTHING && touch_kind(-50, 60) == TOUCH_NOTHING);
}

static void test_touch_queue(void)
{
    static touch_queue_t t;
    touch_point_t p;
    bool fresh;
#define GET(ms) touch_get(&t, ms, &p, &fresh)
    CHECK(!GET(0) && !fresh && !p.down);
    // A fast swipe while LVGL draws for 200 ms: beginning, way and end all arrive, in this order
    for (int i = 0; i < 10; i++) touch_put(&t, true, 300 - 20 * i, 100, 1000 + 10 * i);
    touch_put(&t, false, 0, 0, 1140);
    CHECK(GET(1200) && fresh && p.down && p.first && p.x == 300 && p.ms == 1000);
    for (int i = 1; i < 10; i++) CHECK(GET(1200) && p.down && !p.first && p.x == 300 - 20 * i);
    CHECK(!GET(1200) && fresh && !p.down && p.x == 120 && p.y == 100);   // released where the finger was last
    CHECK(touch_kind(p.x - 300, 0) == TOUCH_LEFT);
    CHECK(!GET(1300) && !fresh && !p.down);
    // Resting finger: stays pressed, without new points
    touch_put(&t, true, 5, 6, 2000);
    CHECK(!GET(2001) && fresh && p.down);
    CHECK(!GET(9000) && !fresh && p.down && p.x == 5);
    touch_put(&t, false, 0, 0, 9001);
    CHECK(!GET(9002) && !p.down);
    // Touched while the display is dark (LVGL paused): do not catch up later, not even the rest of a long touch
    touch_put(&t, true, 1, 1, 10000);
    touch_put(&t, false, 0, 0, 10050);
    touch_put(&t, true, 2, 2, 11000);
    CHECK(!GET(12500) && !fresh && !p.down);
    touch_put(&t, true, 3, 3, 12600);
    CHECK(!GET(12601) && !fresh && !p.down);
    touch_put(&t, false, 0, 0, 12700);
    touch_put(&t, true, 4, 4, 12800);
    CHECK(!GET(12801) && fresh && p.down && p.x == 4);
    touch_put(&t, false, 0, 0, 12900);
    CHECK(!GET(12901) && !p.down);
    // Full: the release never gets lost, and the last point is right
    for (int i = 0; i < 500; i++) touch_put(&t, true, i % 480, 7, 20000 + i);
    touch_put(&t, false, 0, 0, 20600);
    touch_put(&t, true, 9, 9, 20700);                       // no space left: leave it out completely
    touch_put(&t, false, 0, 0, 20800);
    int n = 0;
    bool more;
    do { more = GET(20800); n++; } while (more);
    CHECK(n <= TOUCH_QUEUE && !p.down && p.x == 19 && p.y == 7);
    touch_put(&t, true, 8, 8, 21000);
    CHECK(!GET(21001) && p.down && p.first && p.x == 8);
}

static void test_places(void)
{
    factory();
    CHECK(cfg_server_place(1) == PLACE_OTHER && cfg_server_place(0) == PLACE_OTHER && cfg_server_place(999) == PLACE_OTHER);
    DO("{\"op\":\"wg_set\",\"conf\":\"[Interface]\\nPrivateKey=" K1 "\\nAddress=10.0.0.5/24\\n[Peer]\\nPublicKey=" K2 "\\nEndpoint=h.example:5\"}");
    reboot();
    CHECK(cfg_server_place(1) == PLACE_HOME && shows("\"place\":\"home\""));   // never chosen, but in the home network
    DO("{\"op\":\"server_set\",\"index\":1,\"name\":\"Mac\",\"url\":\"mac.local:1\",\"token\":\"x\",\"place\":\"work\"}");
    CHECK(cfg_server_place(2) == PLACE_WORK && cfg_server_place(1) == PLACE_HOME);
    NO("{\"op\":\"server_set\",\"index\":1,\"name\":\"Anders\",\"url\":\"mac.local:1\",\"place\":\"mond\"}", "request");
    CHECK(!strcmp(s_book.srv[1].name, "Mac"));
    reboot();
    CHECK(cfg_server_place(2) == PLACE_WORK && !cfg_restart_needed());
    DO("{\"op\":\"server_set\",\"index\":1,\"name\":\"Mac\",\"url\":\"mac.local:1\",\"place\":\"other\"}");
    CHECK(cfg_server_place(2) == PLACE_OTHER && !cfg_restart_needed());   // only a symbol: counts at once
    DO("{\"op\":\"server_set\",\"index\":1,\"name\":\"Mac\",\"url\":\"mac.local:1\",\"place\":\"work\"}");
    DO("{\"op\":\"server_del\",\"index\":0}");
    reboot();
    CHECK(cfg_server_id() == 2 && cfg_server_place(2) == PLACE_WORK);   // belongs to the number, not to the place
}

static void test_access(void)
{
    int wrong = 0;
    CHECK(!setup_let_in(NULL, "123456", true, &wrong) && !setup_let_in(NULL, "123456", false, &wrong));   // foreign website
    CHECK(setup_let_in("-", "123456", true, &wrong) && !setup_let_in("-", "123456", false, &wrong) && wrong == 0);
    CHECK(!setup_let_in("", "", false, &wrong) && !setup_let_in("", "123456", false, &wrong) && wrong == 0);
    for (int i = 0; i < 9; i++) CHECK(!setup_let_in("000000", "123456", false, &wrong));
    CHECK(setup_let_in("123456", "123456", false, &wrong) && wrong == 9);
    CHECK(!setup_let_in("1234567", "123456", false, &wrong) && !setup_let_in("123456", "123456", false, &wrong));   // guessed too often
    CHECK(setup_let_in("-", "123456", true, &wrong));   // does not count in the box's own Wi-Fi
#define IP(a, b, c, d) (*(const uint32_t *)(const unsigned char[4]){a, b, c, d})
    CHECK(setup_own_wifi(IP(192, 168, 4, 2), 0) && setup_own_wifi(IP(192, 168, 4, 2), IP(192, 168, 2, 55)));
    CHECK(!setup_own_wifi(IP(192, 168, 2, 9), IP(192, 168, 2, 55)) && !setup_own_wifi(0, 0));
    CHECK(!setup_own_wifi(IP(192, 168, 4, 2), IP(192, 168, 4, 77)));   // foreign network with the same addresses
}

static void test_old_servers(void)   // format of 2026-12-22: servers without numbers
{
    factory();
    cfg_server_t old[CFG_SERVERS] = {{"A", "http://a:1", "ta"}, {"B", "http://b:1", "tb"}};
    strcpy(s_space, "kiste");
    nvs_set_blob(1, "servers", old, sizeof(old));
    reboot();
    int id = 0;
    CHECK(cfg_server_id() == 1 && !strcmp(cfg_server()->token, "ta") && cfg_server_at(1, &id) && id == 2);
}

static void test_dns(void)
{
    static const unsigned char ip[4] = {192, 168, 4, 1};
    unsigned char q[64] = {0x12, 0x34, 1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 7, 'c', 'a', 'p', 't', 'i', 'v', 'e', 5, 'a', 'p', 'p', 'l', 'e', 0, 0, 1, 0, 1};
    unsigned char p[64];
    memcpy(p, q, 64);
    CHECK(setup_dns_reply(p, 31, 64, ip) == 47 && p[0] == 0x12 && (p[2] & 0x80) && p[7] == 1 && memcmp(p + 43, ip, 4) == 0);
    memcpy(p, q, 64);
    p[28] = 28;                                             // AAAA: empty answer
    CHECK(setup_dns_reply(p, 31, 64, ip) == 31 && p[7] == 0);
    for (int n = 0; n < 31; n++) {                          // cut off: never read beyond the end
        unsigned char *cut = malloc(n ? n : 1);
        memcpy(cut, q, n);
        CHECK(setup_dns_reply(cut, n, n, ip) == 0);
        free(cut);
    }
    memcpy(p, q, 64);
    p[12] = 0xC0;                                           // a pointer instead of a name
    CHECK(setup_dns_reply(p, 31, 64, ip) == 0);
    memcpy(p, q, 64);
    CHECK(setup_dns_reply(p, 31, 40, ip) == 0);             // no space for the answer
}

// Leaves the box in German
static void test_language(void)
{
    char code[8];
    factory();
    CHECK(!cfg_lang_stored(code) && !strcmp(cfg_lang(), "en") && !strcmp(tr("Settings"), "Settings"));
    CHECK(shows("\"langs\":[\"en\",\"de\"]") && !shows("\"lang\":"));
    NO("{\"op\":\"lang_set\"}", "save");
    NO("{\"op\":\"lang_set\",\"lang\":\"xx\"}", "save");
    DO("{\"op\":\"lang_set\",\"lang\":\"en\"}");
    CHECK(!cfg_restart_needed() && shows("\"lang\":\"en\""));   // chosen, but as before
    DO("{\"op\":\"lang_set\",\"lang\":\"de\"}");
    CHECK(cfg_restart_needed() && !strcmp(tr("Settings"), "Settings"));   // never half in one and half in the other
    reboot();
    s_used_lang = -1;
    CHECK(!cfg_restart_needed() && !strcmp(cfg_lang(), "de") && !strcmp(tr("Settings"), "Einstellungen"));
    CHECK(!strcmp(tr("not in the list"), "not in the list") && !strcmp(tr_month(2), "März") && !strcmp(tr_day(7), ""));
}

static void test_design(void)
{
    factory();
    CHECK(!strcmp(cfg_design(), ""));
    CHECK(cfg_design_set("seventies") && !cfg_design_set(NULL) && !cfg_design_set("123456789012345678901234"));
    CHECK(!strcmp(cfg_design(), "seventies") && !cfg_restart_needed());   // changes at once
    reboot();
    CHECK(!strcmp(cfg_design(), "seventies"));   // also if there is no such design: its card may come back
}

static bool tunes(const char *json);

static void test_done_sound(void)
{
    factory();
    CHECK(!cfg_done_sound());                               // only for those who want it
    CHECK(cfg_done_sound_set(true) && cfg_done_sound());
    tunes("{\"sleep_after\":30}");
    reboot();
    CHECK(cfg_done_sound() && !cfg_restart_needed());       // whatever the server says about other things
    CHECK(cfg_done_sound_set(false) && !cfg_done_sound());
    reboot();
    CHECK(!cfg_done_sound());
}

static void test_levels(void)
{
    factory();
    CHECK(cfg_level(CFG_VOLUME) == 100 && cfg_level(CFG_BRIGHTNESS) == 70);
    CHECK(cfg_level_set(CFG_VOLUME, 0) && cfg_level_set(CFG_BRIGHTNESS, 35) && cfg_level_set(CFG_BRIGHTNESS, 35));
    CHECK(!cfg_level_set(CFG_BRIGHTNESS, 19) && !cfg_level_set(CFG_VOLUME, 101) && !cfg_level_set(CFG_VOLUME, -1));   // never a black display
    reboot();
    CHECK(cfg_level(CFG_VOLUME) == 0 && cfg_level(CFG_BRIGHTNESS) == 35);
    const uint8_t broken = 5;
    blob_set("brightness", &broken, 1);
    reboot();
    CHECK(cfg_level(CFG_VOLUME) == 0 && cfg_level(CFG_BRIGHTNESS) == 70);
}

static void test_time_zone(void)
{
    factory();
    CHECK(!strcmp(cfg_tz(), "CET-1CEST,M3.5.0,M10.5.0/3"));   // until a server tells
    CHECK(cfg_tz_set("EST5EDT,M3.2.0,M11.1.0") && !strcmp(cfg_tz(), "EST5EDT,M3.2.0,M11.1.0"));
    CHECK(!cfg_tz_set(NULL) && !cfg_tz_set("") && !cfg_tz_set("x\ny z") && !cfg_tz_set("CET-1CEST,M3.5.0,M10.5.0/3,and,much,too,long,for,it"));
    reboot();
    CHECK(!strcmp(cfg_tz(), "EST5EDT,M3.2.0,M11.1.0"));
    CHECK(cfg_tz_set("<+04>-4") && !strcmp(cfg_tz(), "<+04>-4"));
}

static bool tunes(const char *json)
{
    cJSON *j = cJSON_Parse(json);
    const bool r = cfg_tunes_set(j);
    cJSON_Delete(j);
    return r;
}

static void test_tunes(void)
{
    int dim, dark, sleep;
    factory();
    cfg_screen_times(&dim, &dark, &sleep);
    CHECK(dim == 20 && dark == 60 && sleep == 60 && cfg_tune(TUNE_roam_below) == -72);   // as before there was a server to ask
    CHECK(cfg_tune(TUNE_wifi_power) == 11 && tunes("{\"wifi_power\":20}") && cfg_tune(TUNE_wifi_power) == 20 && tunes("{}"));
    CHECK(!tunes("{}"));                                    // nothing to change, nothing to write
    CHECK(tunes("{\"sleep_after\":30,\"roam_below\":-65,\"new_one\":1}") && !tunes("{\"roam_below\":-65,\"sleep_after\":30}"));
    reboot();
    CHECK(cfg_tune(TUNE_sleep_after) == 30 && cfg_tune(TUNE_roam_below) == -65);
    cfg_screen_times(&dim, &dark, &sleep);
    CHECK(dim == 20 && dark == 30 && sleep == 30);          // only a dark box falls asleep
    CHECK(!cfg_tunes_set(NULL) && !tunes("[]") && cfg_tune(TUNE_sleep_after) == 30);   // an old server says nothing
    CHECK(tunes("{\"sleep_after\":0,\"roam_below\":\"x\"}") && cfg_tune(TUNE_sleep_after) == 60 && cfg_tune(TUNE_roam_below) == -72);
    CHECK(tunes("{\"sleep_after\":1e9,\"dark_after\":5}") && cfg_tune(TUNE_sleep_after) == 60);
    cfg_screen_times(&dim, &dark, &sleep);
    CHECK(dim == 5 && dark == 5 && sleep == 60);
    CHECK(tunes("{}") && cfg_tune(TUNE_dark_after) == 60);   // taken out at the server: the default again
    int16_t fewer[TUNES - 1] = {99};                        // left by a version with another number of them
    blob_set("tunes", fewer, sizeof(fewer));
    reboot();
    CHECK(cfg_tune(TUNE_dim_after) == 20);
}

static void test_usb(void)
{
    static setup_usb_t u;
    int found = 0;
    const char *in = "I (12) wifi: KISTE {no}\nKISTE {\"op\":\"state\"}\r\nKISTE nothing\nKISTE {\"a\":1}\n";
    for (const char *p = in; *p; p++) {
        const char *json = setup_usb_byte(&u, *p);
        if (json) CHECK(!strcmp(json, found++ ? "{\"a\":1}" : "{\"op\":\"state\"}"));
    }
    CHECK(found == 2);
    for (const char *p = "KISTE {"; *p; p++) setup_usb_byte(&u, *p);
    for (int i = 0; i < 5000; i++) CHECK(!setup_usb_byte(&u, 'x'));
    CHECK(!setup_usb_byte(&u, '\n'));   // too long: nothing of it counts
    const char *json = NULL;
    for (const char *p = "KISTE {}\n"; *p; p++) json = setup_usb_byte(&u, *p);
    CHECK(json && !strcmp(json, "{}"));   // and the next line is read again
}

int main(void)
{
    test_design();
    test_time_zone();
    test_tunes();
    test_done_sound();
    test_levels();
    test_usb();
    test_import();
    test_nets();
    test_wireguard();
    test_page();
    test_old_servers();
    test_places();
    test_access();
    test_swipe();
    test_touch_queue();
    test_dns();

    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    char b[40];
    reset_text(b, sizeof(b), 0, 5);
    CHECK(b[0] == 0);
    IN(-5, "being reset right now");
    IN(1, "resets in 1 min");
    IN(3541, "resets in 60 min");
    IN(3600, "resets in 1 h 0 min");
    IN(3 * 3600 + 19 * 60, "resets in 3 h 19 min");
    IN(86399, "resets in 23 h 59 min");
    IN(86400, "resets Thu 05:26");
    IN(7 * 86400, "resets 30 Dec");   // from a week on with the date: a weekday would be wrong
    test_language();
    IN(-5, "wird gerade zurückgesetzt");
    IN(3 * 3600 + 19 * 60, "neu in 3 h 19 min");
    IN(86400, "neu Do 05:26");
    IN(7 * 86400, "neu am 30. Dez.");
    used_text(b, sizeof(b), 0.636f, "");
    CHECK(strcmp(b, "64 %") == 0);
    used_text(b, sizeof(b), 0.636f, "191 $");
    CHECK(strcmp(b, "191 $") == 0);
    used_text(b, sizeof(b), -1, "");
    CHECK(strcmp(b, "-") == 0);
    printf("Settings, setup page and texts: %s\n", s_fail ? "FAILED" : "ok");
    return s_fail != 0;
}
