#ifndef WB_BT_DEVICES_H
#define WB_BT_DEVICES_H

#include "connections.h"
#include <gio/gio.h>

#define BT_ADAPTER "/org/bluez/hci0"
#define BT_ADAPTER_IFACE "org.bluez.Adapter1"
#define BT_DEVICE_IFACE "org.bluez.Device1"
#define BT_PROFILES "/etc/bluetooth/t113boy-reconnect.conf"

/* Foreground and background workers are serialized. All persistence is done
 * inside the foreground worker's guarded write window. */
GKeyFile *bt_profiles_load(const char *file);
bool bt_profiles_any(GKeyFile *profiles);
bool bt_profiles_update(const char *file, const char *address, bool enable);
bool bt_profiles_set_auto(const char *file, const char *address, bool enable);
bool bt_ds4_identity(GVariant *properties, bool discovery);
bool bt_ds4_hid(GVariant *properties);
void bt_pause(const char *address, bool pause);
void bt_resume_all(void);
bool bt_can_update(const struct request *r, GVariant *properties);
char *bt_info_path(const char *adapter, const char *device);
void bt_snapshot(struct connections *out, GVariant *objects, GKeyFile *profiles);

#endif
