#define _GNU_SOURCE
#include "connections.h"
#include "bt_devices.h"
#include "radio_sleep.h"
#include "pair_agent.h"
#include <openssl/evp.h>
#include <openssl/crypto.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/un.h>
#include <unistd.h>

#define SET(dst, ...) g_snprintf(dst, sizeof(dst), __VA_ARGS__)
#define MSG(...) SET(out->message, __VA_ARGS__)
#define SHARE_TOOL "/usr/local/sbin/share"
#define ADAPTER BT_ADAPTER
#define POWERED BT_ADAPTER_IFACE
#define DEVICE BT_DEVICE_IFACE
#define PROPERTIES "org.freedesktop.DBus.Properties"

/* No shell or user-supplied arguments. */
static bool command(char **argv)
{
    int status;
    return g_spawn_sync("/", argv, NULL, G_SPAWN_STDOUT_TO_DEV_NULL |
        G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL, &status, NULL) && status == 0;
}

static bool share(char *action)
{
    return command((char *[]){SHARE_TOOL, action, NULL});
}

static bool mounted(void)
{
    g_autofree char *mounts = NULL;
    return g_file_get_contents("/proc/mounts", &mounts, NULL, NULL) &&
           strstr(mounts, "/dev/mmcblk0p7 /mnt vfat ");
}

const char *wb_request_power(bool restart)
{
    if (share("is_sharing"))
        return "Eject USB storage and stop sharing first";
    if (access("/dev/pmhid-67-soc", F_OK))
        return "STM32 power control unavailable";
    int fd = open("/run/rebooting", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return "Power request unavailable";
    close(fd);
    sync();
    if (command((char *[]){restart ? "/sbin/reboot" : "/sbin/poweroff", NULL}))
        return NULL;
    unlink("/run/rebooting");
    return "Linux rejected the power request";
}

static void storage(const struct request *r, struct connections *out)
{
    if (r->op == SHARE && connection_ftp_alive()) {
        MSG("Stop FTP before sharing over USB");
    } else if (r->op == SHARE && mounted() && !share("is_sharing")) {
        if (!share("is_usb_data_connected")) MSG("USB data cable required");
        else if (!share("start")) {
            if (!mounted() && !share("is_sharing")) share("stop");
            MSG("Sharing failed. Close open files and retry.");
        }
    } else if (r->op == RECLAIM && !mounted() && !share("stop"))
        MSG("Eject on the PC, then retry");
    out->mounted = mounted();
    out->shared = share("is_sharing");
    out->cable = share("is_usb_data_connected");
    if (out->mounted && !out->shared) connection_ftp(r->op, out);
    else {
        connection_ftp_stop();
        if (r->op == FTP_START) MSG("Reclaim SD data first");
    }
    struct statvfs fs;
    if (out->mounted && statvfs("/mnt", &fs) == 0) {
        double unit = fs.f_frsize / 1073741824.0;
        SET(out->status, "%.1f GiB free of %.1f GiB    USB %s",
            fs.f_bavail * unit, fs.f_blocks * unit, out->cable ? "attached" : "detached");
    } else SET(out->status, "%s", out->shared ? "Shared with the PC" : "SD data unmounted");
}

/* Only the system services write their settings on the normally read-only
 * root. Close the write window before reporting the operation complete. */
static bool begin_write(bool *restore)
{
    struct statvfs fs;
    if (statvfs("/", &fs)) return false;
    *restore = (fs.f_flag & ST_RDONLY) != 0;
    return !*restore || !mount(NULL, "/", NULL, MS_REMOUNT, NULL);
}

static void end_write(bool restore, struct connections *out)
{
    if (!restore) return;
    sync();
    if (mount(NULL, "/", NULL, MS_REMOUNT | MS_RDONLY, NULL))
        MSG("Could not restore read-only root");
}

/* Use the private datagram control socket. Passwords never appear in
 * process arguments, shell history, logs, or display snapshots. */
static int control(void)
{
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    struct sockaddr_un local = {.sun_family=AF_UNIX};
    struct sockaddr_un dest = {.sun_family=AF_UNIX, .sun_path="/var/run/wpa_supplicant/wlan0"};
    /* Linux allocates a unique abstract address for a family-only bind. */
    if (bind(fd, (struct sockaddr *)&local, sizeof(sa_family_t)) ||
        connect(fd, (struct sockaddr *)&dest, sizeof(dest))) {
        close(fd);
        return -1;
    }
    return fd;
}

static bool ask(int fd, char *reply, size_t size, const char *fmt, ...)
{
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    bool ok = n > 0 && n < (int)sizeof(line) && send(fd, line, n, 0) == n;
    OPENSSL_cleanse(line, sizeof(line));
    struct pollfd p = {.fd=fd, .events=POLLIN};
    if (!ok || poll(&p, 1, 2000) != 1) return false;
    char ack[32];
    if (!reply) { reply = ack; size = sizeof(ack); }
    ssize_t len = recv(fd, reply, size - 1, 0);
    if (len < 0) return false;
    reply[len] = 0;
    return reply == ack ? !strcmp(ack, "OK\n") : !g_str_has_prefix(reply, "FAIL");
}
#define OK(fd, ...) ask(fd, NULL, 0, __VA_ARGS__)

static void save_wifi(int fd, struct connections *out)
{
    bool restore;
    if (!OK(fd, "SET update_config 1") || !begin_write(&restore)) {
        MSG("Change active, could not save");
        return;
    }
    /* This wpa_supplicant writes <config>.tmp then renames it. Reserve
     * its temporary file with private permissions before SAVE_CONFIG. */
    const char *tmp = "/etc/wpa_supplicant.conf.tmp";
    int file = open(tmp, O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (file >= 0) close(file);
    if (file < 0 || !OK(fd, "SAVE_CONFIG")) {
        if (file >= 0) unlink(tmp);
        MSG("Change active, could not save");
    } else MSG("Network settings saved");
    end_write(restore, out);
}

/* wpa_supplicant escapes binary SSIDs in scan and network lists. */
static bool decode_ssid(const char *s, char dest[33])
{
    size_t n = 0;
    while (*s) {
        unsigned char c = *s++;
        if (c == '\\') {
            c = *s++;
            if (c == 'x' && g_ascii_isxdigit(s[0]) && g_ascii_isxdigit(s[1])) {
                c = g_ascii_xdigit_value(s[0]) * 16 + g_ascii_xdigit_value(s[1]);
                s += 2;
            } else if (c != '\\' && c != '"') return false;
        }
        if (c < 32 || c == 127 || n == 32) return false;
        dest[n++] = c;
    }
    dest[n] = 0;
    return n && g_utf8_validate(dest, -1, NULL);
}

static int current_id(char *s)
{
    char *id = strstr(s, "\nid=");
    return id && strstr(s, "wpa_state=COMPLETED\n") ? atoi(id+4) : -1;
}

static void networks(struct connections *out, char *reply, bool saved, int current)
{
    char *state;
    strtok_r(reply, "\n", &state);
    for (char *row; (row=strtok_r(NULL, "\n", &state));) {
        g_auto(GStrv) part = g_strsplit(row, "\t", -1);
        if (g_strv_length(part) != (saved ? 4u : 5u)) continue;
        char ssid[33];
        if (!decode_ssid(part[saved ? 1 : 4], ssid)) continue;
        int i = 0;
        while (i < out->count && strcmp(out->peers[i].ssid, ssid)) i++;
        if (i == (int)G_N_ELEMENTS(out->peers)) continue;
        struct peer *p = &out->peers[i];
        if (i == out->count) {
            out->count++;
            SET(p->ssid, "%s", ssid);
            SET(p->name, "%s", ssid);
            p->network = -1;
        }
        if (saved) {
            p->network = atoi(part[0]);
            p->saved = true;
            p->connected = p->network == current;
        } else if (!p->address[0] || p->signal < atoi(part[2])) {
            SET(p->address, "%.17s", part[0]);
            p->signal = atoi(part[2]);
            p->security = strstr(part[3], "PSK") ? PSK :
                strstr(part[3], "WPA") || strstr(part[3], "WEP") ||
                strstr(part[3], "RSN") || strstr(part[3], "OWE") ||
                strstr(part[3], "SAE") ? UNSUPPORTED : OPEN;
        }
    }
}

static void hex(char *dest, const unsigned char *src, int len)
{
    for (int i=0; i<len; i++) snprintf(dest+2*i, 3, "%02x", src[i]);
}

static bool configure(int fd, int id, const struct request *r)
{
    const char *ssid = r->target.ssid;
    char encoded[65];
    hex(encoded, (const unsigned char *)ssid, strlen(ssid));
    if (!OK(fd, "SET_NETWORK %d ssid %s", id, encoded)) return false;
    if (r->target.security == OPEN) return OK(fd, "SET_NETWORK %d key_mgmt NONE", id);
    unsigned char key[32];
    bool ok = r->target.security == PSK && strlen(r->password) >= 8 &&
        PKCS5_PBKDF2_HMAC_SHA1(r->password, -1, (const unsigned char *)ssid,
                               strlen(ssid), 4096, sizeof(key), key);
    if (ok) {
        hex(encoded, key, sizeof(key));
        ok = OK(fd, "SET_NETWORK %d key_mgmt WPA-PSK", id) &&
             OK(fd, "SET_NETWORK %d psk %s", id, encoded);
    }
    OPENSSL_cleanse(key, sizeof(key));
    OPENSSL_cleanse(encoded, sizeof(encoded));
    return ok;
}

static void join(int fd, const struct request *r, struct connections *out)
{
    char reply[2048];
    int id = r->target.network;
    if (!r->target.saved) {
        if (!ask(fd, reply, sizeof(reply), "ADD_NETWORK") || !g_ascii_isdigit(reply[0])) {
            MSG("Could not create network"); return;
        }
        id = atoi(reply);
    }
    if ((r->target.saved || configure(fd, id, r)) && OK(fd, "SELECT_NETWORK %d", id)) {
        for (int i=0; i<30; i++) {
            g_usleep(400000);
            if (!ask(fd, reply, sizeof(reply), "STATUS")) break;
            if (current_id(reply) == id) {
                OK(fd, "ENABLE_NETWORK all");
                save_wifi(fd, out);
                return;
            }
        }
    }
    if (!r->target.saved) OK(fd, "REMOVE_NETWORK %d", id);
    OK(fd, "ENABLE_NETWORK all");
    MSG("Join failed. Check signal and password.");
}

static bool wifi_on(void)
{
    GDir *dir = g_dir_open("/sys/class/rfkill", 0, NULL);
    if (!dir) return true;
    bool on = true;
    const char *entry;
    while ((entry=g_dir_read_name(dir))) {
        char path[256];
        g_autofree char *value = NULL;
        SET(path, "/sys/class/rfkill/%s/type", entry);
        if (!g_file_get_contents(path, &value, NULL, NULL) || strcmp(value, "wlan\n")) continue;
        g_autofree char *blocked = NULL;
        SET(path, "/sys/class/rfkill/%s/soft", entry);
        if (g_file_get_contents(path, &blocked, NULL, NULL)) on = blocked[0] == '0';
        break;
    }
    g_dir_close(dir);
    return on;
}

/* The XR829 sometimes needs more than four seconds for a first scan.
 * Keep unsolicited events off the request/reply socket. */
static void scan_wifi(int fd, struct connections *out)
{
    int events = control();
    bool listening = events >= 0 && OK(events, "ATTACH");
    if (!OK(fd, "SCAN")) {
        MSG("Scan busy. Refresh in a few seconds.");
    } else if (listening) {
        gint64 deadline = g_get_monotonic_time() + 10000000;
        struct pollfd p = {.fd=events, .events=POLLIN};
        for (;;) {
            int remaining = (deadline - g_get_monotonic_time()) / 1000;
            if (remaining <= 0 || poll(&p, 1, remaining) != 1) break;
            char line[512];
            ssize_t n = recv(events, line, sizeof(line)-1, 0);
            if (n <= 0) break;
            line[n] = 0;
            if (strstr(line,"CTRL-EVENT-SCAN-RESULTS") || strstr(line,"CTRL-EVENT-SCAN-FAILED")) break;
        }
    } else g_usleep(6000000);
    if (listening) OK(events,"DETACH");
    if (events >= 0) close(events);
}

static void wifi(const struct request *r, struct connections *out)
{
    if (r->op == POWER) {
        if (!command((char *[]){"/usr/sbin/rfkill", r->enable ? "unblock" : "block", "wlan", NULL}))
            MSG("Wi-Fi power change failed");
        g_usleep(300000);
    }
    out->powered = wifi_on();
    if (!out->powered) { SET(out->status, "Wi-Fi off"); return; }
    int fd = control();
    if (fd < 0) { SET(out->status, "Wi-Fi service unavailable"); return; }
    char reply[8192];
    if (r->op == SCAN) {
        scan_wifi(fd, out);
    } else if (r->op == JOIN) join(fd, r, out);
    else if (r->op == DROP_LINK && !OK(fd, "DISCONNECT")) MSG("Disconnect failed");
    else if (r->op == FORGET) {
        if (OK(fd, "REMOVE_NETWORK %d", r->target.network)) save_wifi(fd, out);
        else MSG("Could not forget network");
    } else if (r->op == POWER && r->enable) OK(fd, "RECONNECT");
    int current = -1;
    SET(out->status, "Disconnected");
    if (ask(fd, reply, sizeof(reply), "STATUS")) {
        current = current_id(reply);
        char *ip = strstr(reply, "\nip_address=");
        if (current >= 0) {
            if (ip) ip[1+strcspn(ip+1, "\n")] = 0;
            SET(out->status, "Connected    %s", ip ? ip+12 : "Waiting for IP address");
        }
    } else SET(out->status, "Status unavailable");
    if (ask(fd, reply, sizeof(reply), "LIST_NETWORKS")) networks(out, reply, true, current);
    if (ask(fd, reply, sizeof(reply), "SCAN_RESULTS")) networks(out, reply, false, current);
    if (r->op == SCAN && !out->count) MSG("No networks found. Try Refresh.");
    close(fd);
}

static GVariant *call(GDBusConnection *bus, const char *path, const char *iface,
                      const char *method, GVariant *args)
{
    return g_dbus_connection_call_sync(bus, "org.bluez", path, iface, method,
        args, NULL, G_DBUS_CALL_FLAGS_NONE, 8000, NULL, NULL);
}

static bool action(GDBusConnection *bus, const char *path, const char *iface,
                   const char *method, GVariant *args)
{
    g_autoptr(GVariant) result = call(bus, path, iface, method, args);
    return result != NULL;
}

static bool adapter_power(GDBusConnection *bus, bool enabled)
{
    return action(bus, ADAPTER, PROPERTIES, "Set",
                  g_variant_new("(ssv)", POWERED, "Powered", g_variant_new_boolean(enabled)));
}

static bool pairable(GDBusConnection *bus, bool enabled)
{
    return action(bus, ADAPTER, PROPERTIES, "Set",
                  g_variant_new("(ssv)", POWERED, "Pairable", g_variant_new_boolean(enabled)));
}

/* The T113 kernel forces No Bonding if the adapter isn't pairable, even
 * for an outgoing Pair request. Restore its original mode after Pair. */
static bool pair_device(GDBusConnection *bus, const char *path, struct connections *out)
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
    bool paired = pair_agent_run(bus, path, out->message, sizeof(out->message));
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
    if (!action(bus, r->target.device_path, PROPERTIES, "Set",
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

    /* Only an explicit opt-in can enable a future connection. Removing a
     * bond or changing trust never carries over an old reconnect preference. */
    bool saved = bt_profiles_update(BT_PROFILES, addr, r->op == AUTO_RECONNECT && r->enable);
    if (saved) bt_pause(addr, false);
    if (r->op == FORGET) {
        if (!action(bus, ADAPTER, POWERED, "RemoveDevice", g_variant_new("(o)", path)))
            MSG("Could not remove device");
    } else if (r->op == TRUST_DEVICE && (saved || !r->enable)) {
        set_trust(bus, r, out, info);
    }
    if (!saved && !*out->message) MSG("Cannot save auto reconnect settings");
    end_write(restore, out);
}

static void read_devices(GDBusConnection *bus, struct connections *out, GKeyFile *profiles,
                         GCancellable *cancel)
{
    g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.bluez", "/",
        "org.freedesktop.DBus.ObjectManager", "GetManagedObjects", NULL,
        G_VARIANT_TYPE("(a{oa{sa{sv}}})"), 0, 8000, cancel, NULL);
    if (!reply) return;
    g_autoptr(GVariant) objects = g_variant_get_child_value(reply, 0);
    bt_snapshot(out, objects, profiles);
}

static void bluetooth(const struct request *r, struct connections *out)
{
    SET(out->status, "Bluetooth controller unavailable");
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    if (!bus) return;
    if (r->op == POWER) {
        if (!adapter_power(bus, r->enable)) MSG("Power change failed");
        else if (r->enable) bt_resume_all();
    } else if (r->op == SCAN) {
        if (action(bus, ADAPTER, POWERED, "StartDiscovery", NULL)) {
            g_usleep(6000000);
            action(bus, ADAPTER, POWERED, "StopDiscovery", NULL);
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
            paired = pair_device(bus, path, out);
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
        if (r->op == DROP_LINK || r->op == JOIN)
            bt_pause(r->target.address, r->op == DROP_LINK && r->target.auto_connect);
        if (r->op == JOIN && paired && !action(bus, path, DEVICE, "Connect", NULL) && !*out->message)
            MSG("Paired. Could not open a device profile.");
        if (r->op == DROP_LINK && !action(bus, path, DEVICE, "Disconnect", NULL))
            MSG("Disconnect failed");
    }
    g_autoptr(GKeyFile) profiles = bt_profiles_load(BT_PROFILES);
    read_devices(bus, out, profiles, NULL);
    if (r->op == SCAN && !out->count && !out->message[0]) MSG("No devices found");
}

/* One request at a time. Publish only completed snapshots. */
static GThread *thread;
static gint ready;
static struct connections result;

/* The launcher never waits for an absent peripheral. A foreground request
 * cancels the background pass and its worker joins it before using BlueZ. */
static GThread *retry_thread;
static GCancellable *retry_cancel;
static gint retry_done;
static bool retry_now = true;

/* Target only wlan0's PHY. The XR829 shares hardware with Bluetooth.
 * Keep supplicant and dhcpcd alive so they can reuse the saved network. */
#define WLAN_PHY "/sys/class/net/wlan0/phy80211"
static char wlan_id[16];
static bool rejoin;

static bool wifi_suspend(void)
{
    g_autoptr(GDir) dir = g_dir_open(WLAN_PHY, 0, NULL);
    if (!dir) return false;
    const char *entry;
    while ((entry = g_dir_read_name(dir))) {
        if (!g_str_has_prefix(entry, "rfkill")) continue;
        const char *id = entry + 6;
        if (!*id || strlen(id) >= sizeof wlan_id || id[strspn(id, "0123456789")]) continue;
        g_autofree char *path = g_build_filename(WLAN_PHY, entry, "soft", NULL);
        g_autofree char *blocked = NULL;
        if (!g_file_get_contents(path, &blocked, NULL, NULL) || blocked[0] != '0') return false;
        SET(wlan_id, "%s", id);
        int fd = control();
        char status[2048];
        rejoin = fd >= 0 && ask(fd, status, sizeof status, "STATUS") && current_id(status) >= 0;
        if (fd >= 0) close(fd);
        return command((char *[]){"/usr/sbin/rfkill", "block", wlan_id, NULL});
    }
    return false;
}

static bool wifi_resume(void)
{
    char path[128];
    SET(path, WLAN_PHY "/rfkill%s", wlan_id);
    if (!g_file_test(path, G_FILE_TEST_IS_DIR) ||
        !command((char *[]){"/usr/sbin/rfkill", "unblock", wlan_id, NULL})) return false;
    if (rejoin) {
        int fd = control();
        if (fd >= 0) {
            OK(fd, "RECONNECT");
            close(fd);
        }
    }
    return true;
}

static bool bt_suspend(void)
{
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    if (!bus) return false;
    g_autoptr(GVariant) reply = call(bus, ADAPTER, PROPERTIES, "Get",
                                    g_variant_new("(ss)", POWERED, "Powered"));
    if (!reply) return false;
    g_autoptr(GVariant) value = NULL;
    g_variant_get(reply, "(v)", &value);
    return g_variant_get_boolean(value) && adapter_power(bus, false);
}

static bool bt_resume(void)
{
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    return bus && adapter_power(bus, true);
}

static struct sleep_radio wlan = {.suspend=wifi_suspend, .resume=wifi_resume};
static struct sleep_radio bt = {.suspend=bt_suspend, .resume=bt_resume};

void connections_sleep(bool sleeping)
{
    if (sleeping && retry_cancel) g_cancellable_cancel(retry_cancel);
    if (!sleeping) retry_now = true;
    radio_request(&wlan, sleeping);
    radio_request(&bt, sleeping);
}

void connections_restore(void)
{
    connections_sleep(false);
    radio_wait(&wlan);
    radio_wait(&bt);
}

/* Check only when the idle timer expires. A listening Dropbear socket alone
 * should not keep the screen on. Wi-Fi SSH binds IPv4 port 2222. */
bool connections_in_use(void)
{
    if (connection_ftp_alive()) return true;
    FILE *f = fopen("/proc/net/tcp", "re");
    if (!f) return false;
    char line[512];
    unsigned port, state;
    bool active = false;
    while (fgets(line, sizeof line, f)) {
        if (sscanf(line, " %*u: %*x:%x %*s %x", &port, &state) == 2 &&
            port == 2222 && state == 1) { active = true; break; }
    }
    fclose(f);
    return active;
}

static gpointer reconnect(gpointer arg)
{
    GCancellable *cancel = arg;
    g_autoptr(GKeyFile) profiles = bt_profiles_load(BT_PROFILES);
    if (bt_profiles_any(profiles)) {
        g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, cancel, NULL);
        struct connections list = {.service=BLUETOOTH};
        if (bus) read_devices(bus, &list, profiles, cancel);
        for (int i = 0; list.powered && i < list.count; ++i) {
            if (g_cancellable_is_cancelled(cancel)) break;
            const struct peer *p = &list.peers[i];
            if (!should_reconnect(p)) continue;
            g_autoptr(GVariant) reply = g_dbus_connection_call_sync(bus, "org.bluez",
                p->device_path, DEVICE, "Connect", NULL, G_VARIANT_TYPE_UNIT, 0, 8000, cancel, NULL);
            (void)reply;
        }
    }
    g_atomic_int_set(&retry_done, 1);
    return NULL;
}

static void join_retry(void)
{
    if (retry_thread) g_thread_join(retry_thread);
    retry_thread = NULL;
    g_clear_object(&retry_cancel);
}

void connections_maintain(uint32_t now)
{
    static uint32_t last;
    if (thread || radio_busy(&bt)) return;
    if (retry_thread) {
        if (!g_atomic_int_get(&retry_done)) return;
        join_retry();
    }
    if (!retry_now && now - last < 30000) return;
    retry_now = false;
    last = now;
    if (!g_file_test(BT_PROFILES, G_FILE_TEST_IS_REGULAR)) return;
    g_atomic_int_set(&retry_done, 0);
    retry_cancel = g_cancellable_new();
    retry_thread = g_thread_new("bt-reconnect", reconnect, retry_cancel);
}

static gpointer worker(gpointer arg)
{
    struct request *r = arg;
    join_retry();
    /* A settings request immediately after wake must observe restored power. */
    if (r->service == BLUETOOTH) radio_wait(&bt);
    else radio_wait(&wlan);
    result = (struct connections){.service=r->service};
    if (r->service == WIFI) wifi(r, &result);
    else if (r->service == BLUETOOTH) bluetooth(r, &result);
    else if (r->service == WIFI_SSH) {
        connection_ssh(r, &result);
        if (r->op == KEY_PREVIEW || r->op == KEY_INSTALL) {
            if (!mounted() || share("is_sharing") || connection_ftp_alive())
                SET(result.message, "Reclaim USB storage and stop FTP first");
            else ssh_import("/mnt/t113boy.pub", r, &result);
        }
    }
    else storage(r, &result);
    OPENSSL_cleanse(r, sizeof(*r));
    g_free(r);
    g_atomic_int_set(&ready, 1);
    return NULL;
}

void connection_start(const struct request *request)
{
    struct request *r = g_new(struct request, 1);
    *r = *request;
    if (retry_cancel) g_cancellable_cancel(retry_cancel);
    if (r->service == BLUETOOTH && r->enable &&
        (r->op == AUTO_RECONNECT || r->op == POWER)) retry_now = true;
    pair_agent_reset();
    g_atomic_int_set(&ready, 0);
    thread = g_thread_new("connections", worker, r);
}

void connection_finish(void)
{
    if (thread) g_thread_join(thread);
    thread = NULL;
}

bool connection_poll(struct connections *out)
{
    if (!thread || !g_atomic_int_get(&ready)) return false;
    connection_finish();
    *out = result;
    OPENSSL_cleanse(result.ftp_password, sizeof result.ftp_password);
    return true;
}
