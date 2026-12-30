#ifndef T113_DS4_POLICY_H
#define T113_DS4_POLICY_H

#include "connections.h"
#include <string.h>

/* A controller seen on USB can only select its own address. A Start-key
 * window requires a single unambiguous, recently advertised controller. */
static inline const struct peer *ds4_select(const struct connections *list, const char *address)
{
    if (!list->powered || list->count == 64) return NULL;
    const struct peer *match = NULL;
    for (int i = 0; i < list->count; ++i) {
        const struct peer *p = &list->peers[i];
        if (!p->ds4_candidate || p->saved || p->blocked ||
            (*address && strcmp(p->address, address))) continue;
        if (match) return NULL;
        match = p;
    }
    return match;
}

struct ds4_retry {
    int64_t next;
    unsigned delay;
};

/* Use monotonic seconds. A successful connection or opt-out clears the
 * delay so a later disconnect can be handled immediately. */
static inline bool ds4_due(struct ds4_retry *state, const struct peer *p, int64_t now)
{
    if (!p->ds4 || !should_reconnect(p)) {
        *state = (struct ds4_retry){0};
        return false;
    }
    if (now < state->next) return false;
    state->delay = !state->delay ? 5 : state->delay == 5 ? 15 : 30;
    state->next = now + state->delay;
    return true;
}

#endif
