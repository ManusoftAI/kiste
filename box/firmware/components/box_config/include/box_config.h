// Everything the user configures: Wi-Fi networks, servers and WireGuard. Stored in the internal flash (NVS, namespace
// "kiste"), never on the microSD: whoever takes the card out must not find passwords on it.
// Filled in through the setup page (box_setup.c, setup_api.c). Tests: tests/box/test_config.c
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CFG_NETS 20
#define CFG_SERVERS 4

// ------------------------------------------------------------------ Wi-Fi networks, most recently used first
#define NET_TUNNEL 1   // use WireGuard here
#define NET_HOME 2     // preferred over all others in sight
#define NET_NEW NET_TUNNEL   // a network the user only picked on the screen: could be anybody's

typedef struct {
    char ssid[33];
    char pwd[65];
    uint8_t flags;
} cfg_net_t;

// Exact name first, then without spaces, case and punctuation: "Alex’s iPhone" is hard to type. out may be NULL.
bool cfg_net_find(const char *ssid, cfg_net_t *out);
int cfg_net_flags(const char *ssid);                          // NET_NEW if unknown
void cfg_net_used(const char *ssid, const char *pwd);         // connected: to the front, new ones are added
bool cfg_net_set(const char *ssid, const char *pwd, int flags);   // pwd NULL = keep the stored one
bool cfg_net_rename(const char *from, const char *to);        // false = "from" is unknown or "to" is taken
void cfg_net_forget(const char *ssid);
int cfg_net_list(cfg_net_t *out, int max);

// ------------------------------------------------------------------ Servers
typedef struct {
    char name[24];
    char url[81];      // http://host[:port], without a slash at the end
    char token[129];
} cfg_server_t;

// Changes on the setup page apply when the voice engine takes them over between two conversations (cfg_servers_apply).
// A pointer stays valid forever, but may be outdated. Whoever needs address and token takes it once, or they may not match.
const cfg_server_t *cfg_server(void);                         // the one in use; empty strings if there is none
const cfg_server_t *cfg_server_home(void);                    // the first one: firmware updates, status and log
int cfg_server_id(void);                                      // number of the one in use, kept for life; 1 if there is none
const cfg_server_t *cfg_server_at(int index, int *id);        // NULL = no more; id may be NULL
bool cfg_server_use(int id);                                  // remembered; only the voice engine calls this (ve_use_server)
int cfg_servers_next_id(void);                                // which one will be in use after cfg_servers_apply, 0 = nothing changed
bool cfg_servers_apply(void);                                 // only the voice engine; true = there was a change
// Is this address inside the home network, so that away from home it is only the right computer through the tunnel?
bool cfg_behind_tunnel(const char *url);
// Where a server is: only a symbol for the user, who should see at once when talking through the computer of the company.
// Never chosen: PLACE_HOME if the address is in the home network. Applies at once.
enum { PLACE_OTHER, PLACE_HOME, PLACE_WORK, PLACE_CLOUD, PLACES };
int cfg_server_place(int id);
bool cfg_server_set_place(int id, int place);
int cfg_server_stored_id(int index);                          // number of the stored server at this position, 0 = none
// What is stored, which is what the setup page shows and changes
int cfg_server_list(cfg_server_t *out, int max);
bool cfg_server_set(int index, const cfg_server_t *s);        // index == count: a new one
bool cfg_server_remove(int index);

// ------------------------------------------------------------------ WireGuard
typedef struct {
    char key[45], peer[45], psk[45];      // psk empty = none
    char host[80];
    uint16_t port;
    char addr[16];                        // own address in the tunnel
    char net[16], mask[16];               // network behind the tunnel
} cfg_wg_t;

const cfg_wg_t *cfg_wg(void);                                 // NULL = not set up; constant, changes apply after a restart
bool cfg_wg_stored(cfg_wg_t *out);
bool cfg_wg_parse(const char *conf, cfg_wg_t *out);           // text of a .conf file
bool cfg_wg_set(const cfg_wg_t *wg);                          // NULL = remove

// ------------------------------------------------------------------ Language of the screens (box_lang.h)
const char *cfg_lang(void);                                   // "en" if never chosen; constant, changes apply after a restart
bool cfg_lang_stored(char out[8]);                            // false = never chosen
bool cfg_lang_set(const char *code);                          // false also if there is no such language

// ------------------------------------------------------------------ Design of the screens (box_ui/ui_theme.h)
const char *cfg_tz(void);                                     // time zone of the first server, as a POSIX rule
bool cfg_tz_set(const char *rule);                            // false if it is none
const char *cfg_design(void);                                 // its id, "" if never chosen. It may be on a card that is not there
bool cfg_design_set(const char *id);                          // only from the screens

// ------------------------------------------------------------------ Sound at the end of an answer
bool cfg_done_sound(void);                                    // also while the display is on; off if never chosen
bool cfg_done_sound_set(bool on);                             // applies at once; false = not stored

// ------------------------------------------------------------------ Volume and brightness, in percent
// What the user has set: by hand or by voice. The display itself may be darker at the moment, see box_power.c.
enum { CFG_VOLUME, CFG_BRIGHTNESS, CFG_LEVELS };
int cfg_level(int which);
bool cfg_level_set(int which, int percent);                   // writes to the flash: at the end of a movement, not all the time

bool cfg_empty(void);                                         // fresh from the factory: start with the setup
bool cfg_restart_needed(void);                                // WireGuard or the language differs from what is in use

#ifdef __cplusplus
}
#endif
