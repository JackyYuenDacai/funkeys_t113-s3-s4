#include "bt_devices.h"
#include "ds4_pad.h"
#include <string.h>

#define GROUP "Auto reconnect"

static bool valid_address(const char *address)
{
    if (!address || strlen(address) != 17) return false;
    for (int i = 0; i < 17; ++i) {
        if (i % 3 == 2 ? address[i] != ':' : !g_ascii_isxdigit(address[i])) return false;
    }
    return true;
}

char *bt_info_path(const char *adapter, const char *device)
{
    if (!valid_address(adapter) || !valid_address(device)) return NULL;
    return g_build_filename("/var/lib/bluetooth", adapter, device, "info", NULL);
}

GKeyFile *bt_profiles_load(const char *file)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(GKeyFile) prefs = g_key_file_new();
    if (!g_key_file_load_from_file(prefs, file, G_KEY_FILE_NONE, &error) &&
        !g_error_matches(error, G_FILE_ERROR, G_FILE_ERROR_NOENT)) return NULL;
    return g_steal_pointer(&prefs);
}

bool bt_profiles_any(GKeyFile *profiles)
{
    if (!profiles) return false;
    g_auto(GStrv) keys = g_key_file_get_keys(profiles, GROUP, NULL, NULL);
    for (int i = 0; keys && keys[i]; ++i)
        if (valid_address(keys[i]) && g_key_file_get_boolean(profiles, GROUP, keys[i], NULL))
            return true;
    return false;
}

static bool store_preference(const char *file, const char *address, bool enable, bool clear)
{
    if (!valid_address(address)) return false;
    g_autoptr(GKeyFile) prefs = bt_profiles_load(file);
    if (!prefs) return false;
    if (!clear) g_key_file_set_boolean(prefs, GROUP, address, enable);
    else if (!g_key_file_remove_key(prefs, GROUP, address, NULL)) return true;
    return g_key_file_save_to_file(prefs, file, NULL);
}

bool bt_profiles_update(const char *file, const char *address, bool enable)
{
    return store_preference(file, address, enable, !enable);
}

/* A DS4 has a default-on policy. An explicit off must survive a restart. */
bool bt_profiles_set_auto(const char *file, const char *address, bool enable)
{
    return store_preference(file, address, enable, false);
}

/* Use the remote name, never a locally edited alias. Before SDP finishes,
 * accept a classic DS4 name + gamepad class only for a scoped discovery.
 * A conflicting vendor/product must always win over a familiar name. */
bool bt_ds4_identity(GVariant *d, bool discovery)
{
    const char *name = "", *id = "";
    guint32 device_class = 0;
    guint16 appearance = 0;
    g_variant_lookup(d, "Name", "&s", &name);
    g_variant_lookup(d, "Modalias", "&s", &id);
    g_variant_lookup(d, "Class", "u", &device_class);
    g_variant_lookup(d, "Appearance", "q", &appearance);
    if (!*id && !strcmp(name, "Pocket 74 DS4") && appearance == 0x03c4) return true;
    if (*id) {
        if (strlen(id) != 19 || g_ascii_strncasecmp(id, "usb:v054cp", 10) ||
            g_ascii_tolower(id[14]) != 'd') return false;
        for (int i = 15; i < 19; ++i) if (!g_ascii_isxdigit(id[i])) return false;
        return !g_ascii_strncasecmp(id+10, "05c4", 4) ||
               !g_ascii_strncasecmp(id+10, "09cc", 4);
    }
    return discovery && (device_class & 0x1ffc) == 0x0508 &&
           !strcmp(name, "Wireless Controller");
}

/* After pairing wait for SDP/GATT, including for pads without a PnP ID.
 * Never auto-trust a device solely because of an advertised gamepad name. */
bool bt_ds4_hid(GVariant *d)
{
    gboolean resolved = FALSE;
    if (!bt_ds4_identity(d, false) ||
        !g_variant_lookup(d, "ServicesResolved", "b", &resolved) || !resolved) return false;
    g_autoptr(GVariant) uuids = g_variant_lookup_value(d, "UUIDs", G_VARIANT_TYPE_STRING_ARRAY);
    if (!uuids) return false;
    GVariantIter it;
    g_variant_iter_init(&it, uuids);
    const char *id;
    while (g_variant_iter_next(&it, "&s", &id)) {
        if (!g_ascii_strcasecmp(id, "00001124-0000-1000-8000-00805f9b34fb") ||
            !g_ascii_strcasecmp(id, "00001812-0000-1000-8000-00805f9b34fb")) return true;
    }
    return false;
}

/* Startup also keeps a process-local pause for other peripherals. */
static GHashTable *paused;

void bt_pause(const char *address, bool pause)
{
    if (pause) {
        if (!paused) paused = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
        g_hash_table_add(paused, g_strdup(address));
    } else if (paused) g_hash_table_remove(paused, address);
}

void bt_resume_all(void)
{
    g_clear_pointer(&paused, g_hash_table_unref);
}

static bool flag(GVariant *props, const char *name)
{
    gboolean value = FALSE;
    return g_variant_lookup(props, name, "b", &value) && value;
}

/* Re-check the identity and bond on BlueZ before changing any permissions.
 * A stale selection must never grant trust to a replacement device. */
bool bt_can_update(const struct request *r, GVariant *properties)
{
    const char *address;
    if (!properties || !r->target.saved || !valid_address(r->target.address) ||
        !g_variant_lookup(properties, "Address", "&s", &address) ||
        strcmp(address, r->target.address) || !flag(properties, "Paired")) return false;
    if (r->op == FORGET || !r->enable) return true;
    return !flag(properties, "Blocked") &&
           (r->op == TRUST_DEVICE || (r->op == AUTO_RECONNECT && flag(properties, "Trusted")));
}

void bt_snapshot(struct connections *out, GVariant *objects, GKeyFile *profiles)
{
    /* The caller owns an initially empty snapshot. Keep its operation result. */
    GVariantIter it;
    g_variant_iter_init(&it, objects);
    const char *path;
    GVariant *entry;
    int connected = 0;
    while (g_variant_iter_next(&it, "{&o@a{sa{sv}}}", &path, &entry)) {
        g_autoptr(GVariant) interfaces = entry;
        if (!strcmp(path, BT_ADAPTER)) {
            g_autoptr(GVariant) a = g_variant_lookup_value(interfaces, BT_ADAPTER_IFACE, NULL);
            if (a) {
                out->powered = flag(a, "Powered");
                g_strlcpy(out->status, "Bluetooth off", sizeof(out->status));
            }
            continue;
        }
        if (!g_str_has_prefix(path, BT_ADAPTER "/dev_") ||
            strlen(path) >= sizeof(out->peers[0].device_path) ||
            out->count >= (int)G_N_ELEMENTS(out->peers)) continue;
        g_autoptr(GVariant) d = g_variant_lookup_value(interfaces, BT_DEVICE_IFACE, NULL);
        const char *addr, *alias;
        if (!d || !g_variant_lookup(d, "Address", "&s", &addr) || !valid_address(addr)) continue;
        if (!g_variant_lookup(d, "Alias", "&s", &alias) || !*alias) alias = addr;
        struct peer *p = &out->peers[out->count++];
        g_strlcpy(p->device_path, path, sizeof(p->device_path));
        g_strlcpy(p->address, addr, sizeof(p->address));
        g_snprintf(p->name, sizeof(p->name), "%.60s", alias);
        if (!g_utf8_validate(p->name, -1, NULL)) g_strlcpy(p->name, addr, sizeof(p->name));
        p->saved = flag(d, "Paired");
        p->connected = flag(d, "Connected");
        p->trusted = flag(d, "Trusted");
        p->blocked = flag(d, "Blocked");
        p->ds4 = bt_ds4_identity(d, false);
        gint16 rssi;
        p->ds4_candidate = !p->saved && !p->blocked &&
            g_variant_lookup(d, "RSSI", "n", &rssi) && bt_ds4_identity(d, true);
        p->auto_connect = p->saved && p->trusted && profiles &&
            (g_key_file_has_key(profiles, GROUP, addr, NULL) ?
             g_key_file_get_boolean(profiles, GROUP, addr, NULL) : p->ds4);
        p->auto_paused = p->auto_connect && paused && g_hash_table_contains(paused, addr);
        if (p->connected) {
            ++connected;
            g_autoptr(GVariant) level = g_variant_lookup_value(interfaces, "org.bluez.Battery1", NULL);
            p->battery_valid = level && g_variant_lookup(level, "Percentage", "y", &p->battery) &&
                               p->battery <= 100;
            /* Classic HID may have no Battery1 interface. Only associate
             * a supply with the same Bluetooth address as this peer. */
            if (!p->battery_valid) {
                int percent = ds4_pad_battery(addr);
                if (percent >= 0) {
                    p->battery = (guint8)percent;
                    p->battery_valid = true;
                }
            }
        }
    }
    if (out->powered)
        g_snprintf(out->status, sizeof(out->status), "%d connected    %d devices", connected, out->count);
}
