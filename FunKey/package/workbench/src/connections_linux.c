#define _GNU_SOURCE
#include "connections.h"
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
#include <sys/statvfs.h>
#include <sys/un.h>
#include <unistd.h>

#define SET(dst, ...) g_snprintf(dst, sizeof(dst), __VA_ARGS__)
#define MSG(...) SET(out->message, __VA_ARGS__)
#define SHARE_TOOL "/usr/local/sbin/share"
#define ADAPTER "/org/bluez/hci0"
#define POWERED "org.bluez.Adapter1"
#define DEVICE "org.bluez.Device1"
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

static void storage(const struct request *r, struct connections *out)
{
    if (r->op == SHARE && mounted() && !share("is_sharing")) {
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

static gboolean flag(GVariant *props, const char *key)
{
    gboolean b = FALSE;
    g_variant_lookup(props, key, "b", &b);
    return b;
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

static void bluetooth(const struct request *r, struct connections *out)
{
    SET(out->status, "Bluetooth controller unavailable");
    g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
    if (!bus) return;
    if (r->op == POWER) {
        if (!action(bus, ADAPTER, PROPERTIES, "Set", g_variant_new("(ssv)", POWERED,
                    "Powered", g_variant_new_boolean(r->enable)))) MSG("Power change failed");
    } else if (r->op == SCAN) {
        if (action(bus, ADAPTER, POWERED, "StartDiscovery", NULL)) {
            g_usleep(6000000);
            action(bus, ADAPTER, POWERED, "StopDiscovery", NULL);
        } else MSG("Discovery failed. Check Bluetooth power.");
    } else if (r->op == JOIN || r->op == FORGET || r->op == DROP_LINK) {
        /* LE identity resolution can change Address while the object path stays put. */
        const char *path = r->target.device_path;
        if (!g_str_has_prefix(path, ADAPTER "/dev_") || !g_variant_is_object_path(path)) {
            MSG("Invalid Bluetooth device");
            return;
        }
        bool paired = r->target.saved;
        if (r->op == FORGET || (r->op == JOIN && !paired)) {
            bool restore;
            if (!begin_write(&restore)) { MSG("Cannot save pairing settings"); return; }
            if (r->op == FORGET) {
                if (!action(bus, ADAPTER, POWERED, "RemoveDevice", g_variant_new("(o)", path)))
                    MSG("Could not remove device");
            } else {
                paired = pair_device(bus, path, out);
            }
            end_write(restore, out);
        }
        if (r->op == JOIN && paired && !action(bus, path, DEVICE, "Connect", NULL))
            MSG("Paired. Could not open a device profile.");
        if (r->op == DROP_LINK && !action(bus, path, DEVICE, "Disconnect", NULL))
            MSG("Disconnect failed");
    }
    g_autoptr(GVariant) reply = call(bus, "/", "org.freedesktop.DBus.ObjectManager",
                                     "GetManagedObjects", NULL);
    if (!reply) return;
    g_autoptr(GVariant) objects = g_variant_get_child_value(reply, 0);
    GVariantIter it;
    g_variant_iter_init(&it, objects);
    const char *path;
    GVariant *entry;
    int connected = 0;
    while (g_variant_iter_next(&it, "{&o@a{sa{sv}}}", &path, &entry)) {
        g_autoptr(GVariant) interfaces = entry;
        if (!strcmp(path, ADAPTER)) {
            g_autoptr(GVariant) a = g_variant_lookup_value(interfaces, POWERED, NULL);
            if (a) {
                out->powered = flag(a, "Powered");
                SET(out->status, "Bluetooth %s", out->powered ? "on" : "off");
            }
        }
        if (!g_str_has_prefix(path, ADAPTER "/dev_") || strlen(path) >= sizeof(out->peers[0].device_path)
            || out->count >= (int)G_N_ELEMENTS(out->peers)) continue;
        g_autoptr(GVariant) d = g_variant_lookup_value(interfaces, DEVICE, NULL);
        const char *addr, *alias;
        if (!d || !g_variant_lookup(d, "Address", "&s", &addr)) continue;
        if (!g_variant_lookup(d, "Alias", "&s", &alias)) alias = addr;
        struct peer *p = &out->peers[out->count++];
        SET(p->device_path, "%s", path);
        SET(p->address, "%s", addr);
        SET(p->name, "%.60s", alias);
        if (!g_utf8_validate(p->name, -1, NULL)) SET(p->name, "%s", addr);
        p->saved = flag(d, "Paired");
        p->connected = flag(d, "Connected");
        if (p->connected) connected++;
    }
    if (out->powered) SET(out->status, "%d connected    %d devices", connected, out->count);
    if (r->op == SCAN && !out->count && !out->message[0]) MSG("No devices found");
}

/* One request at a time. Publish only completed snapshots. */
static GThread *thread;
static gint ready;
static struct connections result;
static gpointer worker(gpointer arg)
{
    struct request *r = arg;
    result = (struct connections){.service=r->service};
    if (r->service == WIFI) wifi(r, &result);
    else if (r->service == BLUETOOTH) bluetooth(r, &result);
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
    return true;
}
