#ifndef WB_BT_LINUX_H
#define WB_BT_LINUX_H

#include "bt_devices.h"

#define DS4_REQUEST "/run/t113-ds4.request"
#define DS4_SERVICE "/run/t113-ds4.lock"
#define DS4_WINDOW 45

bool begin_write(bool *restore);
void end_write(bool restore, struct connections *out);
bool bt_power(GDBusConnection *bus, bool enabled);
bool bt_suspend_adapter(GDBusConnection *bus);
void bluetooth(const struct request *r, struct connections *out);
void read_devices(GDBusConnection *bus, struct connections *out, GKeyFile *profiles,
                  GCancellable *cancel);
bool bt_action(GDBusConnection *bus, const char *path, const char *iface,
               const char *method, GVariant *args);
bool bt_pair_ds4(GDBusConnection *bus, const struct peer *pad, struct connections *out);
bool bt_hold_ds4(const char *addr, bool hold);
bool bt_ds4_held(const char *addr);
bool bt_ds4_request(void);
bool bt_ds4_running(void);
int bt_lock(const char *file);
#define BT_WORKER_LOCK "/run/t113-bluetooth.lock"

#endif
