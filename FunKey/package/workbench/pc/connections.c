/* Simulator only. Never touch the PC's radios or storage. */
#include "../src/connections.h"
#include <stdio.h>

static struct connections demo[3];
static struct connections *current;
static bool off[2];

void connection_start(const struct request *r)
{
    current = &demo[r->service];
    current->service = r->service;
    if (r->service == USB_STORAGE) {
        if (r->op == SHARE || r->op == RECLAIM) current->shared = r->op == SHARE;
        current->mounted = !current->shared;
        current->cable = true;
    } else {
        if (r->op == POWER) off[r->service] = !r->enable;
        current->powered = !off[r->service];
        if (r->op == SCAN) {
            current->count = 1;
            current->peers[0] = (struct peer){.security=PSK, .name="Demo device", .signal=-55};
        }
        if (r->op == JOIN || r->op == DROP_LINK || r->op == FORGET) {
            current->peers[0].connected = r->op == JOIN;
            current->peers[0].saved = r->op != FORGET;
        }
    }
    snprintf(current->status, sizeof(current->status), "Simulation only");
}

bool connection_poll(struct connections *out) { *out = *current; return true; }
void connection_finish(void) {}
