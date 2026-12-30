/* Simulator only. Never touch the PC's radios or storage. */
#include "../src/connections.h"
#include <stdio.h>
#include <string.h>

static const struct {
    const char *name;
    enum pair_kind kind;
    const char *code;
} devices[] = {
    {"Demo device", PAIR_NONE, ""},
    {"Legacy PIN speaker", PAIR_PIN, "0042"},
    {"Passkey sensor", PAIR_PASSKEY, "012345"},
    {"Compare numbers", PAIR_COMPARE, "001234"},
    {"Demo keyboard", PAIR_DISPLAY, "000321"},
    {"Pairing request", PAIR_AUTHORIZE, ""}
};
enum { DEMO_DS4 = sizeof(devices) / sizeof(devices[0]) };

static struct connections demo[4];
static struct connections *current;
static bool off[2], sleeping;

bool connections_in_use(void) { return connection_ftp_alive(); }
void connections_sleep(bool sleep) { sleeping = sleep; }
void connections_restore(void) { sleeping = false; }
static struct pair_prompt prompt;
static unsigned sequence, polls;
static int pairing;

static void scan(void)
{
    if (current->count) return; /* Retain simulated bonds across scans. */
    if (current->service == WIFI) {
        current->count = 1;
        current->peers[0] = (struct peer){.security=PSK, .name="Demo device", .signal=-55};
        return;
    }
    current->count = DEMO_DS4;
    for (int i=0; i<current->count; i++) {
        struct peer *p = &current->peers[i];
        snprintf(p->name, sizeof(p->name), "%s", devices[i].name);
        snprintf(p->address, sizeof(p->address), "02:00:00:00:00:%02X", (unsigned)i & 255);
    }
}

static void change_link(const struct request *r)
{
    for (int i=0; i<current->count; i++) {
        struct peer *p = &current->peers[i];
        if (strcmp(p->address, r->target.address)) continue;
        if (r->op == TRUST_DEVICE && p->saved) {
            p->trusted = r->enable;
            if (!p->trusted) p->auto_connect = p->auto_paused = false;
        } else if (r->op == AUTO_RECONNECT && p->saved && p->trusted) {
            p->auto_connect = r->enable;
            p->auto_paused = false;
        } else if (current->service == BLUETOOTH && r->op == JOIN && !p->saved &&
                   i < DEMO_DS4 && devices[i].kind != PAIR_NONE) {
            pairing = i;
            polls = 0;
            sequence++;
            if (!sequence) sequence = 1;
            prompt = (struct pair_prompt){.id=sequence, .kind=devices[i].kind};
            if (prompt.kind == PAIR_DISPLAY || prompt.kind == PAIR_COMPARE)
                snprintf(prompt.code, sizeof(prompt.code), "%s", devices[i].code);
        } else if (r->op == JOIN || r->op == DROP_LINK || r->op == FORGET) {
            if (current->service == BLUETOOTH && r->op == JOIN && !p->saved) p->trusted = true;
            p->connected = r->op == JOIN;
            p->saved = r->op != FORGET;
            p->auto_paused = r->op == DROP_LINK && p->auto_connect;
            if (r->op == FORGET) p->trusted = p->auto_connect = false;
        }
        return;
    }
}

void connections_maintain(uint32_t now)
{
    (void)now;
    struct connections *bt = &demo[BLUETOOTH];
    if (bt->powered) {
        for (int i = 0; i < bt->count; ++i)
            if (should_reconnect(&bt->peers[i])) bt->peers[i].connected = true;
    }
}

bool connection_ftp_alive(void) { return !!*demo[USB_STORAGE].ftp_host; }
void connection_ftp_stop(void)
{
    demo[USB_STORAGE].ftp_host[0] = 0;
    demo[USB_STORAGE].ftp_password[0] = 0;
}

void connection_start(const struct request *r)
{
    current = &demo[r->service];
    current->service = r->service;
    current->message[0] = 0;
    if (r->service == WIFI_SSH) {
        current->fingerprint[0] = 0;
        if (r->op == KEY_PREVIEW)
            strcpy(current->fingerprint, "SHA256:0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefg");
        if (r->op == KEY_INSTALL && *r->fingerprint)
            strcpy(current->message, "Simulated key authorized");
        if (r->op == POWER) current->powered = r->enable;
    } else if (r->service == USB_STORAGE) {
        if (r->op == SHARE || r->op == RECLAIM) current->shared = r->op == SHARE;
        current->mounted = !current->shared;
        current->cable = true;
        if (r->op == FTP_START && current->mounted) {
            strcpy(current->ftp_host, "192.0.2.1");
            strcpy(current->ftp_password, "SIMULATOR");
        }
        if (r->op == FTP_STOP) connection_ftp_stop();
    } else {
        if (r->op == POWER) off[r->service] = !r->enable;
        current->powered = !sleeping && !off[r->service];
        if (!current->powered) {
            for (int i=0; i<current->count; i++) {
                current->peers[i].connected = false;
                current->peers[i].auto_paused = false;
            }
        }
        if (r->op == SCAN) scan();
        if (r->op == PAIR_DS4 && r->service == BLUETOOTH && current->powered) {
            scan();
            current->count = DEMO_DS4 + 1;
            current->peers[DEMO_DS4] = (struct peer){
                .name="Wireless Controller", .address="02:00:00:00:04:00", .ds4=true,
                .connected=true, .saved=true, .trusted=true, .auto_connect=true
            };
            strcpy(current->message, "Hold SHARE + PS within 45 s, then Refresh");
        }
        if (r->op == JOIN || r->op == DROP_LINK || r->op == FORGET ||
            r->op == TRUST_DEVICE || r->op == AUTO_RECONNECT) change_link(r);
    }
    snprintf(current->status, sizeof(current->status), "Simulation only");
}

struct pair_prompt connection_prompt(void) { return prompt; }
void connection_finish(void) { prompt = (struct pair_prompt){0}; }

void connection_reply(unsigned id, const char *answer)
{
    if (!prompt.id || (id != prompt.id && (id != 0 || answer != NULL))) return;
    if (!answer) {
        snprintf(current->message, sizeof(current->message), "Pairing cancelled");
    } else if (prompt.kind == PAIR_DISPLAY) {
        return; /* The remote keyboard must finish entering the code. */
    } else {
        bool typed = prompt.kind == PAIR_PIN || prompt.kind == PAIR_PASSKEY;
        if (!strcmp(answer, typed ? devices[pairing].code : ""))
            current->peers[pairing].trusted = current->peers[pairing].saved = current->peers[pairing].connected = true;
        else
            snprintf(current->message, sizeof(current->message), "Incorrect code. Try pairing again.");
    }
    connection_finish();
}

bool connection_poll(struct connections *out)
{
    if (prompt.kind == PAIR_DISPLAY) {
        /* Advance the mock keyboard deterministically, without host input. */
        prompt.entered = ++polls / 24;
        if (prompt.entered > 6) {
            current->peers[pairing].trusted = current->peers[pairing].saved = current->peers[pairing].connected = true;
            connection_finish();
        }
    }
    if (prompt.id) return false;
    *out = *current;
    if (out->service == BLUETOOTH) {
        for (int i = 0; i < out->count; ++i) {
            struct peer *p = &out->peers[i];
            p->battery_valid = p->connected && i != 1;
            p->battery = i == 2 ? 0 : 83;
        }
    }
    return true;
}
