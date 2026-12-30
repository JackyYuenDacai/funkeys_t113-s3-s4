#define _GNU_SOURCE
#include "bt_linux.h"
#include "pair_agent.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>

#define SET(dst, ...) g_snprintf(dst, sizeof(dst), __VA_ARGS__)
#define MSG(...) SET(out->message, __VA_ARGS__)
#define ADAPTER BT_ADAPTER
#define POWERED BT_ADAPTER_IFACE
#define DEVICE BT_DEVICE_IFACE
#define PROPERTIES "org.freedesktop.DBus.Properties"

/* Only the system services write their settings on the normally read-only
 * root. Close the write window before reporting the operation complete. */
bool begin_write(bool *restore)
{
    struct statvfs fs;
    if (statvfs("/", &fs)) return false;
    *restore = (fs.f_flag & ST_RDONLY) != 0;
    return !*restore || !mount(NULL, "/", NULL, MS_REMOUNT, NULL);
}

void end_write(bool restore, struct connections *out)
{
    if (!restore) return;
    sync();
    if (mount(NULL, "/", NULL, MS_REMOUNT | MS_RDONLY, NULL))
        MSG("Could not restore read-only root");
}

/* A process lock vanishes when the owner exits, even after a crash. */
int bt_lock(const char *file)
{
    int fd = open(file, O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_RDWR, 0600);
    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB)) {
        int error = errno;
        close(fd);
        errno = error;
        return -1;
    }
    return fd;
}

bool bt_ds4_running(void)
{
    int fd = bt_lock(DS4_SERVICE);
    if (fd < 0) return errno == EWOULDBLOCK;
    close(fd);
    return false;
}

bool bt_ds4_request(void)
{
    if (!bt_ds4_running()) return false;
    char until[32];
    g_snprintf(until, sizeof until, "%" G_GINT64_FORMAT,
               g_get_monotonic_time() + DS4_WINDOW * G_TIME_SPAN_SECOND);
    return g_file_set_contents(DS4_REQUEST, until, -1, NULL);
}

/* Holds are per-address and live in RAM. They also prevent the background
 * daemon from undoing a manual Disconnect when a game takes the screen. */
static char *hold_path(const char *addr)
{
    if (strlen(addr) != 17 || addr[strspn(addr, "0123456789abcdefABCDEF:")]) return NULL;
    return g_strconcat("/run/t113-ds4.pause.", addr, NULL);
}

bool bt_hold_ds4(const char *addr, bool hold)
{
    g_autofree char *name = hold_path(addr);
    if (!name) return false;
    if (!hold) return !unlink(name) || errno == ENOENT;
    return g_file_set_contents(name, "", 0, NULL);
}

bool bt_ds4_held(const char *addr)
{
    g_autofree char *name = hold_path(addr);
    return name && g_file_test(name, G_FILE_TEST_EXISTS);
}

static GVariant *call(GDBusConnection *bus, const char *path, const char *iface,
                      const char *method, GVariant *args)
{
    return g_dbus_connection_call_sync(bus, "org.bluez", path, iface, method,
        args, NULL, G_DBUS_CALL_FLAGS_NONE, 8000, NULL, NULL);
}

bool bt_action(GDBusConnection *bus, const char *path, const char *iface,
               const char *method, GVariant *args)
{
    g_autoptr(GVariant) result = call(bus, path, iface, method, args);
    return result != NULL;
}

bool bt_power(GDBusConnection *bus, bool enabled)
{
    return bt_action(bus, ADAPTER, PROPERTIES, "Set",
                  g_variant_new("(ssv)", POWERED, "Powered", g_variant_new_boolean(enabled)));
}

static bool pairable(GDBusConnection *bus, bool enabled)
{
    return bt_action(bus, ADAPTER, PROPERTIES, "Set",
                  g_variant_new("(ssv)", POWERED, "Pairable", g_variant_new_boolean(enabled)));
}

/* The T113 kernel forces No Bonding if the adapter isn't pairable, even
 * for an outgoing Pair request. Restore its original mode after Pair. */
static bool pair_device(GDBusConnection *bus, const char *path, struct connections *out, bool ds4)
{
    g_autoptr(GVariant) reply = call(bus, ADAPTER, PROPERTIES, "Get",
                                    g_variant_new("(ss)", POWERED, "Pairable"));
    if (!reply) { MSG("Could not read Bluetooth pairing mode"); return false; }
    g_autoptr(GVariant) value = NULL;
    g_variant_get(reply, "(v)", &value);
    bool restore = !g_variant_get_boolean(value);
    if (restore && !pairable(bus, true)) {
        MSG("Could not enable Bluetooth pairing");
        return false;
    }
    bool paired = ds4 ? pair_agent_ds4(bus, path, out->message, sizeof(out->message)) :
                       pair_agent_run(bus, path, out->message, sizeof(out->message));
    if (restore && !pairable(bus, false)) MSG("Could not turn off pairing mode");
    return paired;
}

static char *device_info(GDBusConnection *bus, const char *device)
{
    g_autoptr(GVariant) reply = call(bus, ADAPTER, PROPERTIES, "Get",
                                    g_variant_new("(ss)", POWERED, "Address"));
    if (!reply) return NULL;
    g_autoptr(GVariant) value = NULL;
    g_variant_get(reply, "(v)", &value);
    return g_variant_is_of_type(value, G_VARIANT_TYPE_STRING) ?
        bt_info_path(g_variant_get_string(value, NULL), device) : NULL;
}

/* BlueZ 5.55 acknowledges Trusted before its idle callback replaces the
 * device info file. Check metadata only, never read the link keys. */
static void set_trust(GDBusConnection *bus, const struct request *r, struct connections *out,
                      const char *info)
{
    struct stat before, after;
    bool existed = info && stat(info, &before) == 0;
    if (!bt_action(bus, r->target.device_path, PROPERTIES, "Set",
                g_variant_new("(ssv)", DEVICE, "Trusted", g_variant_new_boolean(r->enable)))) {
        MSG("Could not update device trust");
        return;
    }
    for (int i = 0; i < 40; ++i) {
        g_usleep(25000);
        if (info && stat(info, &after) == 0 && after.st_size > 0 &&
            (!existed || before.st_ino != after.st_ino || before.st_size != after.st_size ||
             before.st_mtime != after.st_mtime)) return;
    }
    MSG("Trust changed. Could not confirm storage.");
}

static void update_device(GDBusConnection *bus, const struct request *r, struct connections *out)
{
    const char *path = r->target.device_path, *addr = r->target.address;
    g_autoptr(GVariant) reply = call(bus, path, PROPERTIES, "GetAll", g_variant_new("(s)", DEVICE));
    g_autoptr(GVariant) props = reply ? g_variant_get_child_value(reply, 0) : NULL;
    if (!bt_can_update(r, props)) {
        MSG("Device unavailable or changed. Refresh and retry.");
        return;
    }
    g_autofree char *info = r->op == TRUST_DEVICE ? device_info(bus, addr) : NULL;
    bool restore;
    if (!begin_write(&restore)) { MSG("Cannot save Bluetooth settings"); return; }

    bool ds4 = bt_ds4_identity(props, false);
    if (r->op == FORGET) {
        if (!bt_action(bus, ADAPTER, POWERED, "RemoveDevice", g_variant_new("(o)", path)))
            MSG("Could not remove device");
    } else if (r->op == TRUST_DEVICE) {
        set_trust(bus, r, out, info);
    }
    /* A failed Forget or trust change must leave a manual opt-out intact. */
    if (!*out->message) {
        bool saved = r->op == AUTO_RECONNECT && ds4 ?
            bt_profiles_set_auto(BT_PROFILES, addr, r->enable) :
            bt_profiles_update(BT_PROFILES, addr, r->op == AUTO_RECONNECT && r->enable);
        if (saved) {
            bt_pause(addr, false);
            if (ds4) bt_hold_ds4(addr, false);
        } else MSG("Cannot save auto reconnect settings");
    }
    end_write(restore, out);
}

void read_devices(GDBusConnection *bus, struct connections *out, GKeyFile *profiles,
                  GCancellable *cancel)
{
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.bluez", "/",
        "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL,
        G_VARIANT_TYPE("(a{oa{sa{sv}}})"), 0, 8000, cancel, NULL);
    if (!reply) return;
    g_autoptr(GVariant) objects = g_variant_get_child_value(reply, 0);
    bt_snapshot(out, objects, profiles);
    for (int i = 0; i < out->count; ++i) {
        struct peer *p = &out->peers[i];
        if (p->ds4 && p->auto_connect) p->auto_paused = bt_ds4_held(p->address);
    }
}

void bluetooth(const struct request *r, struct connections *out)
{
    SET(out->status, "Bluetooth controller unavailable");
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    if (!bus) return;
    if (r->op == POWER) {
        if (!bt_power(bus, r->enable)) MSG("Power change failed");
        else if (r->enable) bt_resume_all();
    } else if (r->op == PAIR_DS4) {
        if (bt_ds4_request()) MSG("Hold SHARE + PS within 45 s, then Refresh");
        else MSG("DS4 service unavailable");
    } else if (r->op == SCAN) {
        if (bt_action(bus, ADAPTER, POWERED, "StartDiscovery", NULL)) {
            g_usleep(6000000);
            bt_action(bus, ADAPTER, POWERED, "StopDiscovery", NULL);
        } else MSG("Discovery failed. Check Bluetooth power.");
    } else if (r->op == JOIN || r->op == FORGET || r->op == DROP_LINK ||
               r->op == TRUST_DEVICE || r->op == AUTO_RECONNECT) {
        /* LE identity resolution can change Address while the object path stays put. */
        const char *path = r->target.device_path;
        if (!g_str_has_prefix(path, ADAPTER "/dev_") || !g_variant_is_object_path(path)) {
            MSG("Invalid Bluetooth device");
            return;
        }
        bool paired = r->target.saved;
        if (r->op == FORGET || r->op == TRUST_DEVICE || r->op == AUTO_RECONNECT) {
            update_device(bus, r, out);
        } else if (r->op == JOIN && !paired) {
            bool restore;
            if (!begin_write(&restore)) { MSG("Cannot save pairing settings"); return; }
            paired = pair_device(bus, path, out, false);
            if (paired) {
                /* Only a new, locally requested bond gets automatic trust.
                 * Revalidate its address and paired/blocked state through
                 * the same path as manual trust before restoring read-only. */
                struct request trust = {.service=BLUETOOTH, .op=TRUST_DEVICE,
                                        .enable=true, .target=r->target};
                trust.target.saved = true;
                update_device(bus, &trust, out);
            }
            end_write(restore, out);
        }
        if (r->op == DROP_LINK || r->op == JOIN) {
            bool hold = r->op == DROP_LINK && r->target.auto_connect;
            bt_pause(r->target.address, hold);
            if (r->target.ds4 && !bt_hold_ds4(r->target.address, hold))
                MSG("Could not save the DS4 connection pause");
        }
        if (r->op == JOIN && paired && !bt_action(bus, path, DEVICE, "Connect", NULL) && !*out->message)
            MSG("Paired. Could not open a device profile.");
        if (r->op == DROP_LINK && !bt_action(bus, path, DEVICE, "Disconnect", NULL))
            MSG("Disconnect failed");
    }
    g_autoptr(GKeyFile) profiles = bt_profiles_load(BT_PROFILES);
    read_devices(bus, out, profiles, NULL);
    if (r->op == POWER && r->enable && out->powered)
        for (int i = 0; i < out->count; ++i)
            if (out->peers[i].ds4 && bt_hold_ds4(out->peers[i].address, false))
                out->peers[i].auto_paused = false;
    if (r->op == SCAN && !out->count && !out->message[0]) MSG("No devices found");
}

bool bt_suspend_adapter(GDBusConnection *bus)
{
    g_autoptr(GVariant) reply = call(bus, ADAPTER, PROPERTIES, "Get",
                                    g_variant_new("(ss)", POWERED, "Powered"));
    if (!reply) return false;
    g_autoptr(GVariant) value = NULL;
    g_variant_get(reply, "(v)", &value);
    return g_variant_get_boolean(value) && bt_power(bus, false);
}

/* The window is consumed by ONE new bond. Check the live remote identity
 * again before Pair, then require a verified identity before granting trust.
 * Manual pairing retains its existing PIN/confirmation path. */
bool bt_pair_ds4(GDBusConnection *bus, const struct peer *pad, struct connections *out)
{
    const char *path = pad->device_path;
    g_autoptr(GVariant) reply = call(bus, path, PROPERTIES, "GetAll", g_variant_new("(s)", DEVICE));
    g_autoptr(GVariant) d = reply ? g_variant_get_child_value(reply, 0) : NULL;
    const char *addr;
    gboolean paired, blocked;
    if (!d || !g_variant_lookup(d, "Address", "&s", &addr) || strcmp(addr, pad->address) ||
        !g_variant_lookup(d, "Paired", "b", &paired) || paired ||
        !g_variant_lookup(d, "Blocked", "b", &blocked) || blocked ||
        !bt_ds4_identity(d, true)) return false;

    bool restore;
    if (!begin_write(&restore)) { MSG("Cannot save DS4 pairing"); return false; }
    bool ok = pair_device(bus, path, out, true);
    if (ok) {
        struct request trust = {.service=BLUETOOTH, .op=TRUST_DEVICE, .enable=true, .target=*pad};
        trust.target.saved = true;
        /* SDP can publish the Sony PnP ID just after Pair completes. */
        ok = false;
        for (int i = 0; i < 30; ++i) {
            g_autoptr(GVariant) current = call(bus, path, PROPERTIES, "GetAll", g_variant_new("(s)", DEVICE));
            g_autoptr(GVariant) props = current ? g_variant_get_child_value(current, 0) : NULL;
            if (!bt_can_update(&trust, props)) break;
            if (bt_ds4_hid(props)) {
                g_autofree char *info = device_info(bus, addr);
                set_trust(bus, &trust, out, info);
                ok = !out->message[0];
                break;
            }
            g_usleep(100000);
        }
        if (!ok && !out->message[0]) MSG("Unverified controller. Check Bluetooth settings.");
    }
    end_write(restore, out);
    return ok;
}
