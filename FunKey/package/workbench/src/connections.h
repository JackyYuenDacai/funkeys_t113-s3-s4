#ifndef WB_CONNECTIONS_H
#define WB_CONNECTIONS_H

#include "wb.h"

enum service { WIFI, BLUETOOTH, USB_STORAGE, WIFI_SSH };
enum operation { STATUS, POWER, SCAN, JOIN, DROP_LINK, FORGET, SHARE, RECLAIM,
                 TRUST_DEVICE, AUTO_RECONNECT, FTP_START, FTP_STOP, KEY_PREVIEW, KEY_INSTALL,
                 PAIR_DS4 };
enum security { OPEN, PSK, UNSUPPORTED };

/* Only display/compare prompts carry a code. Entered secrets travel back
 * in a single reply, never in a shared view or a saved peer record. */
enum pair_kind { PAIR_NONE, PAIR_PIN, PAIR_PASSKEY, PAIR_COMPARE, PAIR_AUTHORIZE, PAIR_DISPLAY };
struct pair_prompt {
    unsigned id;
    enum pair_kind kind;
    char code[17];
    unsigned entered;
};
struct pair_prompt connection_prompt(void);
/* NULL cancels the pairing attempt. An empty string confirms a match. */
void connection_reply(unsigned id, const char *answer);

struct peer {
    char name[64], address[18];
    union {
        char ssid[33];
        char device_path[48];
    };
    int network, signal;
    enum security security;
    bool connected, saved;
    bool trusted, blocked, auto_connect, auto_paused, ds4, ds4_candidate;
    bool battery_valid;
    uint8_t battery;
};
struct connections {
    enum service service;
    char fingerprint[51];
    bool powered, shared, mounted, cable;
    char ftp_host[16], ftp_password[13];
    char status[72], message[64];
    int count;
    struct peer peers[64];
};
struct request {
    enum service service;
    char fingerprint[51];
    enum operation op;
    bool enable;
    struct peer target;
    char password[64];
};

/* The worker owns a copy of the request. No LVGL calls off the main thread. */
void connection_start(const struct request *request);
bool connection_poll(struct connections *out);
void connection_finish(void);
void ssh_import(const char *path, const struct request *r, struct connections *out);
void connection_ssh(const struct request *request, struct connections *out);
void connection_ftp(enum operation op, struct connections *out);
void connection_ftp_stop(void);
bool connection_ftp_alive(void);
/* Called from the launcher outside Settings. Never starts a pairing request. */
void connections_maintain(uint32_t now);
bool connections_in_use(void);
void connections_sleep(bool sleeping);
void connections_restore(void);
static inline bool should_reconnect(const struct peer *p)
{
    return p->saved && p->trusted && p->auto_connect && !p->connected &&
           !p->blocked && !p->auto_paused;
}
void connections_enter(enum service service);
bool connections_tick(void);
bool storage_reclaimed(void);
bool connections_key(enum key key);
void connections_tap(int index);
bool connections_keyboard(void);
void connections_view(struct view *v);
void connections_leave(void);
#endif
