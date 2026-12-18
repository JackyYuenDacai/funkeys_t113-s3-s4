#ifndef WB_PAIR_AGENT_H
#define WB_PAIR_AGENT_H

#include <gio/gio.h>
#include <stdbool.h>
#include <stddef.h>

/* Run on the connection worker, on the same bus as Device1.Pair. */
void pair_agent_reset(void);
bool pair_agent_run(GDBusConnection *bus, const char *device, char *message, size_t size);

#endif
