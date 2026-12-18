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

static struct connections demo[3];
static struct connections *current;
static bool off[2];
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
    current->count = sizeof(devices) / sizeof(devices[0]);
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
        if (current->service == BLUETOOTH && r->op == JOIN && !p->saved && devices[i].kind != PAIR_NONE) {
            pairing = i;
            polls = 0;
            sequence++;
            if (!sequence) sequence = 1;
            prompt = (struct pair_prompt){.id=sequence, .kind=devices[i].kind};
            if (prompt.kind == PAIR_DISPLAY || prompt.kind == PAIR_COMPARE)
                snprintf(prompt.code, sizeof(prompt.code), "%s", devices[i].code);
        } else {
            p->connected = r->op == JOIN;
            p->saved = r->op != FORGET;
        }
        return;
    }
}

void connection_start(const struct request *r)
{
    current = &demo[r->service];
    current->service = r->service;
    current->message[0] = 0;
    if (r->service == USB_STORAGE) {
        if (r->op == SHARE || r->op == RECLAIM) current->shared = r->op == SHARE;
        current->mounted = !current->shared;
        current->cable = true;
    } else {
        if (r->op == POWER) off[r->service] = !r->enable;
        current->powered = !off[r->service];
        if (!current->powered)
            for (int i=0; i<current->count; i++) current->peers[i].connected = false;
        if (r->op == SCAN) scan();
        if (r->op == JOIN || r->op == DROP_LINK || r->op == FORGET) change_link(r);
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
            current->peers[pairing].saved = current->peers[pairing].connected = true;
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
            current->peers[pairing].saved = current->peers[pairing].connected = true;
            connection_finish();
        }
    }
    if (prompt.id) return false;
    *out = *current;
    return true;
}
