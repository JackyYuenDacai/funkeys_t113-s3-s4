#ifndef WB_CONNECTIONS_H
#define WB_CONNECTIONS_H

#include "wb.h"

enum service { WIFI, BLUETOOTH, USB_STORAGE };
enum operation { STATUS, POWER, SCAN, JOIN, DROP_LINK, FORGET, SHARE, RECLAIM };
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
};
struct connections {
    enum service service;
    bool powered, shared, mounted, cable;
    char status[72], message[64];
    int count;
    struct peer peers[64];
};
struct request {
    enum service service;
    enum operation op;
    bool enable;
    struct peer target;
    char password[64];
};

/* The worker owns a copy of the request. No LVGL calls off the main thread. */
void connection_start(const struct request *request);
bool connection_poll(struct connections *out);
void connection_finish(void);
void connections_enter(enum service service);
bool connections_tick(void);
bool connections_key(enum key key);
void connections_tap(int index);
bool connections_keyboard(void);
void connections_view(struct view *v);
void connections_leave(void);
#endif
