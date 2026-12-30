/* A private BlueZ agent exists only for the selected outbound Pair call.
 * The worker owns GDBus objects and dispatches callbacks on its own context.
 * LVGL only sees a snapshot and replies to a particular prompt ID. */
#include "pair_agent.h"
#include "connections.h"
#include <string.h>

#define AGENT_PATH "/org/t113boy/Startup/Pairing"
#define MANAGER "org.bluez.AgentManager1"
#define DEVICE_IFACE "org.bluez.Device1"
#define OBJECT "<arg type='o'/>"
#define NUMBER "<arg type='u'/>"
static const char xml[] =
    "<node><interface name='org.bluez.Agent1'>"
    "<method name='Release'/><method name='Cancel'/>"
    "<method name='RequestPinCode'>" OBJECT "<arg type='s' direction='out'/></method>"
    "<method name='RequestPasskey'>" OBJECT "<arg type='u' direction='out'/></method>"
    "<method name='RequestConfirmation'>" OBJECT NUMBER "</method>"
    "<method name='RequestAuthorization'>" OBJECT "</method>"
    "<method name='DisplayPinCode'>" OBJECT "<arg type='s'/></method>"
    "<method name='DisplayPasskey'>" OBJECT NUMBER "<arg type='q'/></method>"
    "<method name='AuthorizeService'>" OBJECT "<arg type='s'/></method>"
    "</interface></node>";

static GMutex lock;
static unsigned sequence;
static struct {
    struct pair_prompt prompt;
    bool cancelled, submitted;
    char answer[17];
} ui;

static void wipe(void *data, size_t size)
{
    volatile unsigned char *p = data;
    while (size--) *p++ = 0;
}

void pair_agent_reset(void)
{
    g_mutex_lock(&lock);
    wipe(&ui, sizeof(ui));
    g_mutex_unlock(&lock);
}

struct pair_prompt connection_prompt(void)
{
    g_mutex_lock(&lock);
    struct pair_prompt p = ui.prompt;
    g_mutex_unlock(&lock);
    return p;
}

void connection_reply(unsigned id, const char *answer)
{
    g_mutex_lock(&lock);
    if (!answer && (!id || id == ui.prompt.id)) {
        ui.cancelled = true;
        ui.prompt = (struct pair_prompt){0};
    } else if (answer && id && id == ui.prompt.id && ui.prompt.kind != PAIR_DISPLAY &&
               strlen(answer) < sizeof(ui.answer)) {
        g_strlcpy(ui.answer, answer, sizeof(ui.answer));
        ui.submitted = true;
        ui.prompt = (struct pair_prompt){0};
    }
    g_mutex_unlock(&lock);
}

struct agent {
    GDBusConnection *bus;
    const char *owner, *device;
    GDBusMethodInvocation *pending;
    enum pair_kind kind;
    GCancellable *cancel;
    bool ds4, released, done, paired, timed_out, cancelled;
};

static void reject(GDBusMethodInvocation *inv)
{
    g_dbus_method_invocation_return_dbus_error(inv, "org.bluez.Error.Rejected", "Not requested");
}

/* Called only after checking the BlueZ sender and selected device path. */
static bool ds4_request(const char *method, GVariant *params)
{
    if (!strcmp(method, "RequestAuthorization")) return true;
    if (strcmp(method, "AuthorizeService")) return false;
    const char *uuid;
    g_variant_get_child(params, 1, "&s", &uuid);
    return !g_ascii_strcasecmp(uuid, "00001124-0000-1000-8000-00805f9b34fb") ||
           !g_ascii_strcasecmp(uuid, "00001812-0000-1000-8000-00805f9b34fb");
}

static void dismiss(struct agent *a)
{
    if (a->pending) {
        g_dbus_method_invocation_return_dbus_error(a->pending, "org.bluez.Error.Canceled", "Cancelled");
        a->pending = NULL;
    }
    g_mutex_lock(&lock);
    ui.prompt = (struct pair_prompt){0};
    wipe(ui.answer, sizeof(ui.answer));
    ui.submitted = false;
    g_mutex_unlock(&lock);
}

static void method_call(GDBusConnection *bus, const char *sender, const char *path,
                        const char *iface, const char *method, GVariant *params,
                        GDBusMethodInvocation *inv, gpointer user)
{
    (void)bus;
    (void)path;
    (void)iface;
    struct agent *a = user;
    if (g_strcmp0(sender, a->owner) || a->released) { reject(inv); return; }
    if (!strcmp(method, "Release") || !strcmp(method, "Cancel")) {
        dismiss(a);
        if (!strcmp(method, "Release")) {
            a->released = true;
            g_cancellable_cancel(a->cancel);
        }
        g_dbus_method_invocation_return_value(inv, NULL);
        return;
    }

    const char *device;
    g_variant_get_child(params, 0, "&o", &device);
    if (strcmp(device, a->device) || a->pending || g_cancellable_is_cancelled(a->cancel)) {
        reject(inv);
        return;
    }

    if (a->ds4) {
        /* Check cancellation now, even before the next 40 ms timer tick. */
        g_mutex_lock(&lock);
        bool cancelled = ui.cancelled;
        g_mutex_unlock(&lock);
        if (!cancelled && !a->done && ds4_request(method, params))
            g_dbus_method_invocation_return_value(inv, NULL);
        else reject(inv);
        return;
    }

    struct pair_prompt p = {0};
    if (!strcmp(method, "RequestPinCode")) p.kind = PAIR_PIN;
    else if (!strcmp(method, "RequestPasskey")) p.kind = PAIR_PASSKEY;
    else if (!strcmp(method, "RequestAuthorization")) p.kind = PAIR_AUTHORIZE;
    else if (!strcmp(method, "DisplayPinCode")) {
        const char *pin;
        g_variant_get_child(params, 1, "&s", &pin);
        if (!*pin || strlen(pin) > 16) { reject(inv); return; }
        p.kind = PAIR_DISPLAY;
        g_strlcpy(p.code, pin, sizeof(p.code));
    } else if (!strcmp(method, "RequestConfirmation") || !strcmp(method, "DisplayPasskey")) {
        guint32 key;
        g_variant_get_child(params, 1, "u", &key);
        if (key > 999999) { reject(inv); return; }
        g_snprintf(p.code, sizeof(p.code), "%06u", key);
        p.kind = PAIR_COMPARE;
        if (!strcmp(method, "DisplayPasskey")) {
            guint16 entered;
            g_variant_get_child(params, 2, "q", &entered);
            p.entered = entered;
            p.kind = PAIR_DISPLAY;
        }
    } else {
        /* A pairing request does not grant unrelated service permissions. */
        reject(inv);
        return;
    }

    a->kind = p.kind;
    if (p.kind == PAIR_DISPLAY) g_dbus_method_invocation_return_value(inv, NULL);
    else a->pending = inv; /* Complete this invocation only after the user's reply. */
    g_mutex_lock(&lock);
    /* A typing progress update is still the same keyboard prompt. */
    if (p.kind == PAIR_DISPLAY && ui.prompt.kind == PAIR_DISPLAY &&
        !strcmp(ui.prompt.code, p.code)) p.id = ui.prompt.id;
    else {
        if (!++sequence) ++sequence;
        p.id = sequence;
    }
    if (!ui.cancelled) ui.prompt = p;
    g_mutex_unlock(&lock);
}

static void cancel_pair(struct agent *a)
{
    dismiss(a);
    g_dbus_connection_call(a->bus, a->owner, a->device, DEVICE_IFACE, "CancelPairing",
                           NULL, NULL, 0, 3000, NULL, NULL, NULL);
    g_cancellable_cancel(a->cancel);
}

static gboolean check_answer(gpointer user)
{
    struct agent *a = user;
    if (a->done) return G_SOURCE_REMOVE;
    char answer[17] = {0};
    g_mutex_lock(&lock);
    bool cancel = ui.cancelled, submitted = ui.submitted;
    if (submitted) {
        memcpy(answer, ui.answer, sizeof(answer));
        wipe(ui.answer, sizeof(ui.answer));
        ui.submitted = false;
    }
    g_mutex_unlock(&lock);

    if (cancel) cancel_pair(a);
    else if (submitted && a->pending) {
        GDBusMethodInvocation *inv = a->pending;
        a->pending = NULL;
        size_t n = strlen(answer);
        if (a->kind == PAIR_PIN && n && n <= 16)
            g_dbus_method_invocation_return_value(inv, g_variant_new("(s)", answer));
        else if (a->kind == PAIR_PASSKEY && n && n <= 6 && strspn(answer, "0123456789") == n)
            g_dbus_method_invocation_return_value(inv,
                g_variant_new("(u)", (guint32)g_ascii_strtoull(answer, NULL, 10)));
        else if ((a->kind == PAIR_COMPARE || a->kind == PAIR_AUTHORIZE) && !n)
            g_dbus_method_invocation_return_value(inv, NULL);
        else reject(inv);
    }
    wipe(answer, sizeof(answer));
    return cancel ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
}

static void pair_done(GObject *source, GAsyncResult *result, gpointer user)
{
    struct agent *a = user;
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) reply =
        g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    a->paired = reply != NULL;
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT)) {
        a->timed_out = true;
        cancel_pair(a);
    } else if (error) {
        g_autofree char *remote = g_dbus_error_get_remote_error(error);
        a->timed_out = !g_strcmp0(remote, "org.bluez.Error.AuthenticationTimeout");
        a->cancelled = !g_strcmp0(remote, "org.bluez.Error.AuthenticationCanceled");
    }
    a->done = true;
}

static void pair(struct agent *a, GMainContext *context)
{
    /* B or leaving Settings can cancel while RegisterAgent is in progress. */
    g_mutex_lock(&lock);
    bool cancelled = ui.cancelled;
    g_mutex_unlock(&lock);
    if (cancelled) {
        g_cancellable_cancel(a->cancel);
        return;
    }
    GSource *timer = g_timeout_source_new(40);
    g_source_set_callback(timer, check_answer, a, NULL);
    g_source_attach(timer, context);
    /* Pair must be asynchronous so this context can answer Agent1 calls. */
    g_dbus_connection_call(a->bus, a->owner, a->device, DEVICE_IFACE, "Pair", NULL,
                           G_VARIANT_TYPE_UNIT, 0, a->ds4 ? 18000 : 75000, a->cancel, pair_done, a);
    while (!a->done) g_main_context_iteration(context, TRUE);
    g_source_destroy(timer);
    g_source_unref(timer);
    dismiss(a);
}

static bool run_agent(GDBusConnection *bus, const char *device, char *message, size_t size,
                      bool ds4)
{
    g_autoptr(GVariant) owner = g_dbus_connection_call_sync(bus, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner",
        g_variant_new("(s)", "org.bluez"), G_VARIANT_TYPE("(s)"), 0, 3000, NULL, NULL);
    g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(xml, NULL);
    if (!owner || !info) { g_strlcpy(message, "Bluetooth service unavailable", size); return false; }

    g_autoptr(GMainContext) context = g_main_context_new();
    g_autoptr(GCancellable) cancel = g_cancellable_new();
    struct agent a = {.bus=bus, .device=device, .cancel=cancel, .ds4=ds4};
    g_variant_get(owner, "(&s)", &a.owner);
    static const GDBusInterfaceVTable table = {.method_call=method_call};
    g_main_context_push_thread_default(context);
    guint object = g_dbus_connection_register_object(bus, AGENT_PATH, info->interfaces[0],
                                                     &table, &a, NULL, NULL);
    g_autoptr(GVariant) registered = object ? g_dbus_connection_call_sync(bus, a.owner,
        "/org/bluez", MANAGER, "RegisterAgent",
        g_variant_new("(os)", AGENT_PATH, ds4 ? "NoInputNoOutput" : "KeyboardDisplay"),
        G_VARIANT_TYPE_UNIT, 0, 4000, NULL, NULL) : NULL;
    if (registered) {
        pair(&a, context);
        if (!a.released) {
            g_autoptr(GVariant) removed = g_dbus_connection_call_sync(bus, a.owner, "/org/bluez",
                MANAGER, "UnregisterAgent", g_variant_new("(o)", AGENT_PATH),
                G_VARIANT_TYPE_UNIT, 0, 3000, NULL, NULL);
            (void)removed;
        }
        if (!a.paired)
            g_strlcpy(message, a.timed_out ? "Pairing timed out" :
                a.cancelled || g_cancellable_is_cancelled(cancel) ? "Pairing cancelled" :
                ds4 ? "Pair failed. Hold SHARE and PS, then retry." :
                "Pair failed. Check the code and retry.", size);
    } else g_strlcpy(message, "Could not register the pairing agent", size);
    if (object) g_dbus_connection_unregister_object(bus, object);
    g_main_context_pop_thread_default(context);
    pair_agent_reset();
    return a.paired;
}

bool pair_agent_run(GDBusConnection *bus, const char *device, char *message, size_t size)
{
    return run_agent(bus, device, message, size, false);
}

bool pair_agent_ds4(GDBusConnection *bus, const char *device, char *message, size_t size)
{
    return run_agent(bus, device, message, size, true);
}
