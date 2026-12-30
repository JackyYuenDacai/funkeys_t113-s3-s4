/* System-wide BlueZ worker. It never powers the adapter, changes discovery
 * visibility, or installs a default agent. The launcher can exit for games. */
#define _GNU_SOURCE
#include "bt_linux.h"
#include "ds4_usb.h"
#include "ds4_policy.h"
#include <signal.h>
#include <stdio.h>
#include <unistd.h>
#include <syslog.h>

static volatile sig_atomic_t stop;

static void terminate(int sig)
{
    (void)sig;
    stop = 1;
}

struct enrollment {
    char cable[18], target[18];
    gint64 until, started;
};

static void finish_scan(GDBusConnection *bus, struct enrollment *window)
{
    if (window->started && bus)
        bt_action(bus, BT_ADAPTER, BT_ADAPTER_IFACE, "StopDiscovery", NULL);
    window->started = window->until = 0;
    window->target[0] = 0;
}

static void detect_request(GDBusConnection *bus, struct enrollment *w, gint64 now)
{
    char addr[18];
    bool readable = ds4_usb_address(addr);
    if (ds4_usb_attached()) {
        /* A manually requested scan takes priority over cable detection. */
        if (*w->target) finish_scan(bus, w);
        g_strlcpy(w->cable, readable && !w->until ? addr : "", sizeof w->cable);
    } else if (*w->cable) {
        g_strlcpy(w->target, w->cable, sizeof w->target);
        w->cable[0] = 0;
        w->until = now + DS4_WINDOW * G_TIME_SPAN_SECOND;
    }

    g_autofree char *request = NULL;
    if (g_file_get_contents(DS4_REQUEST, &request, NULL, NULL)) {
        unlink(DS4_REQUEST);
        gint64 until = g_ascii_strtoll(request, NULL, 10);
        if (until > now && until <= now + DS4_WINDOW * G_TIME_SPAN_SECOND) {
            finish_scan(bus, w);
            w->cable[0] = 0;
            w->until = until;
        }
    }
}

static void scan(GDBusConnection *bus, struct enrollment *w, const struct connections *list,
                 gint64 now)
{
    if (now >= w->until) { finish_scan(bus, w); return; }
    for (int i = 0; *w->target && i < list->count; ++i) {
        const struct peer *p = &list->peers[i];
        if (!strcmp(p->address, w->target) && (p->saved || p->blocked)) {
            finish_scan(bus, w);
            return;
        }
    }
    if (!w->started) {
        if (bt_action(bus, BT_ADAPTER, BT_ADAPTER_IFACE, "StartDiscovery", NULL))
            w->started = now;
        return;
    }
    if (now - w->started < 4 * G_TIME_SPAN_SECOND) return;
    const struct peer *pad = ds4_select(list, w->target);
    if (!pad) return;
    int lock = bt_lock(BT_WORKER_LOCK);
    if (lock < 0) return;
    /* Consume before Pair, even on rejection. Never try the next device. */
    finish_scan(bus, w);
    struct connections result = {0};
    if (!stop && bt_pair_ds4(bus, pad, &result))
        syslog(LOG_INFO, "Paired DS4");
    if (*result.message) syslog(LOG_NOTICE, "%s", result.message);
    close(lock);
}

static void reconnect(GDBusConnection *bus, GHashTable *timers, struct connections *list,
                      gint64 now)
{
    int lock = bt_lock(BT_WORKER_LOCK);
    if (lock < 0) return;
    for (int i = 0; !stop && i < list->count; ++i) {
        struct peer *p = &list->peers[i];
        if (!p->ds4 || !p->saved) continue;
        struct ds4_retry *state = g_hash_table_lookup(timers, p->address);
        if (!state) {
            state = g_new0(struct ds4_retry, 1);
            g_hash_table_insert(timers, g_strdup(p->address), state);
        }
        if (bt_ds4_held(p->address)) p->auto_paused = true;
        if (!ds4_due(state, p, now / G_TIME_SPAN_SECOND)) continue;
        /* No wait for an asleep pad. The next snapshot reports success. */
        g_dbus_connection_call(bus, "org.bluez", p->device_path, BT_DEVICE_IFACE,
            "Connect", NULL, NULL, 0, 8000, NULL, NULL, NULL);
    }
    close(lock);
}

static void status(const struct connections *list)
{
    printf("DS4 service %s, Bluetooth %s\n", bt_ds4_running() ? "running" : "stopped",
           list->powered ? "on" : "off or unavailable");
    for (int i = 0; i < list->count; ++i) {
        const struct peer *p = &list->peers[i];
        if (p->ds4) printf("%s %s%s%s reconnect=%s\n", p->address,
            p->connected ? "connected" : p->saved ? "paired" : "nearby",
            p->trusted ? " trusted" : "", p->blocked ? " blocked" : "",
            p->auto_paused ? "paused" : p->auto_connect ? "on" : "off");
    }
}

int main(int argc, char **argv)
{
    bool report = argc == 2 && !strcmp(argv[1], "--status");
    if (argc == 2 && !strcmp(argv[1], "--pair")) {
        if (!bt_ds4_request()) { fputs("DS4 service unavailable\n", stderr); return 1; }
        puts("With Bluetooth on, hold SHARE + PS within 45 seconds.");
        return 0;
    }
    if (argc > 1 && !report) { fputs("usage: t113-ds4 [--pair|--status]\n", stderr); return 2; }
    int lock = report ? -1 : bt_lock(DS4_SERVICE);
    if (!report && lock < 0) return 1;
    struct sigaction action = {.sa_handler=terminate};
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    g_autoptr(GHashTable) timers = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    g_autoptr(GDBusConnection) bus = NULL;
    struct enrollment window = {0};
    bool radio_off = false;
    while (!stop) {
        if (bus && g_dbus_connection_is_closed(bus)) {
            g_clear_object(&bus);
            window.started = 0;
        }
        if (!bus) {
            bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, NULL, NULL);
            if (bus) g_dbus_connection_set_exit_on_close(bus, false);
        }
        struct connections list = {.service=BLUETOOTH};
        g_autoptr(GKeyFile) prefs = bt_profiles_load(BT_PROFILES);
        if (bus) read_devices(bus, &list, prefs, NULL);
        if (report) { status(&list); return bus ? 0 : 1; }
        gint64 now = g_get_monotonic_time();
        detect_request(bus, &window, now);
        /* A successful power cycle, including screen sleep, releases
         * Disconnect holds. A D-Bus outage is not a radio power cycle. */
        if (!list.powered && list.status[0]) radio_off = true;
        if (list.powered && radio_off) {
            for (int i = 0; i < list.count; ++i)
                if (list.peers[i].ds4 && bt_hold_ds4(list.peers[i].address, false))
                    list.peers[i].auto_paused = false;
            radio_off = false;
        }
        if (!list.powered || !prefs) {
            if (window.until) finish_scan(bus, &window);
            window.cable[0] = 0;
            g_hash_table_remove_all(timers);
        } else if (window.until) {
            scan(bus, &window, &list, now);
        } else if (!ds4_usb_attached()) {
            reconnect(bus, timers, &list, now);
        }
        if (!stop) sleep(window.until || *window.cable ? 1 : 3);
    }
    finish_scan(bus, &window);
    close(lock);
    return 0;
}
