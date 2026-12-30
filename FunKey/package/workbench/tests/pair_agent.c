/* Exercise the actual Agent1 protocol over a private bus, without a radio. */
#include "pair_agent.h"
#include "connections.h"
#include <string.h>

#define DEVICE "/org/bluez/hci0/dev_01_02_03_04_05_06"
#define OTHER  "/org/bluez/hci0/dev_11_22_33_44_55_66"
#define HID    "00001124-0000-1000-8000-00805f9b34fb"
#define HOGP   "00001812-0000-1000-8000-00805F9B34FB"
#define AUDIO  "0000110b-0000-1000-8000-00805f9b34fb"

static const char xml[] =
    "<node><interface name='org.bluez.AgentManager1'>"
    "<method name='RegisterAgent'><arg type='o'/><arg type='s'/></method>"
    "<method name='UnregisterAgent'><arg type='o'/></method>"
    "</interface><interface name='org.bluez.Device1'>"
    "<method name='Pair'/><method name='CancelPairing'/>"
    "</interface></node>";

struct scenario {
    const char *method, *device;
    enum pair_kind kind;
    const char *answer;
};

static const struct scenario cases[] = {
    {"RequestPinCode", DEVICE, PAIR_PIN, "0042"},
    {"RequestPasskey", DEVICE, PAIR_PASSKEY, "012345"},
    {"RequestConfirmation", DEVICE, PAIR_COMPARE, ""},
    {"RequestAuthorization", DEVICE, PAIR_AUTHORIZE, ""},
    {"DisplayPinCode", DEVICE, PAIR_DISPLAY, "004200"},
    {"DisplayPasskey", DEVICE, PAIR_DISPLAY, "000321"},
    {"RequestPinCode", DEVICE, PAIR_PIN, NULL}, /* Cancel while waiting for input. */
    {"RegisterAgent", DEVICE, PAIR_NONE, NULL}, /* Cancel before Pair is issued. */
    {"AuthenticationTimeout", DEVICE, PAIR_NONE, NULL},
    {"AuthenticationCanceled", DEVICE, PAIR_NONE, NULL},
    {"Pair", DEVICE, PAIR_NONE, ""}, /* No agent callback required. */
    {"RequestPinCode", OTHER, PAIR_NONE, NULL}
};

/* No DS4 callback may show a manual prompt. A non-null answer indicates
 * the callback should succeed without the test submitting any response. */
static const struct ds4_scenario {
    struct scenario request;
    const char *uuid;
    bool wrong_sender;
} ds4_cases[] = {
    {{"RequestAuthorization", DEVICE, PAIR_NONE, ""}, NULL, false},
    {{"AuthorizeService", DEVICE, PAIR_NONE, ""}, HID, false},
    {{"AuthorizeService", DEVICE, PAIR_NONE, ""}, HOGP, false},
    {{"AuthorizeService", DEVICE, PAIR_NONE, NULL}, AUDIO, false},
    {{"AuthorizeService", DEVICE, PAIR_NONE, NULL}, HID "0", false},
    {{"AuthorizeService", OTHER, PAIR_NONE, NULL}, HID, false},
    {{"RequestAuthorization", OTHER, PAIR_NONE, NULL}, NULL, false},
    {{"AuthorizeService", DEVICE, PAIR_NONE, NULL}, HID, true},
    {{"RequestAuthorization", DEVICE, PAIR_NONE, NULL}, NULL, true},
    {{"RequestPinCode", DEVICE, PAIR_NONE, NULL}, NULL, false},
    {{"RequestPasskey", DEVICE, PAIR_NONE, NULL}, NULL, false},
    {{"RequestConfirmation", DEVICE, PAIR_NONE, NULL}, NULL, false},
    {{"DisplayPinCode", DEVICE, PAIR_NONE, NULL}, NULL, false},
    {{"DisplayPasskey", DEVICE, PAIR_NONE, NULL}, NULL, false}
};

/* Only the test's main thread handles the fake BlueZ service and UI. */
static const struct scenario *scenario;
static const struct ds4_scenario *ds4;
static char *agent;
static GDBusMethodInvocation *pair;
static bool replied, success;
static gint done;

static void agent_reply(GObject *source, GAsyncResult *result, gpointer unused)
{
    (void)unused;
    g_autoptr(GError) error = NULL;
    g_autoptr(GVariant) response =
        g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (!scenario->answer) {
        g_assert_null(response);
        g_assert_true(g_dbus_error_is_remote_error(error));
        if (ds4) {
            g_autofree char *name = g_dbus_error_get_remote_error(error);
            g_assert_cmpstr(name, ==, "org.bluez.Error.Rejected");
        }
        if (pair) g_dbus_method_invocation_return_dbus_error(pair,
            "org.bluez.Error.AuthenticationCanceled", "Pairing canceled");
        pair = NULL;
    } else {
        g_assert_no_error(error);
        if (scenario->kind == PAIR_PIN) {
            const char *pin;
            g_variant_get(response, "(&s)", &pin);
            g_assert_cmpstr(pin, ==, "0042");
        } else if (scenario->kind == PAIR_PASSKEY) {
            guint32 key;
            g_variant_get(response, "(u)", &key);
            g_assert_cmpuint(key, ==, 12345);
        } else g_assert_true(g_variant_is_of_type(response, G_VARIANT_TYPE_UNIT));
        if (scenario->kind != PAIR_DISPLAY) {
            g_dbus_method_invocation_return_value(pair, NULL);
            pair = NULL;
        }
    }
    replied = true;
}

static void bluez_call(GDBusConnection *bus, const char *sender, const char *path,
                       const char *iface, const char *method, GVariant *params,
                       GDBusMethodInvocation *inv, gpointer other_bus)
{
    (void)path;
    (void)iface;
    if (!strcmp(method, "RegisterAgent")) {
        const char *capability;
        g_assert_null(agent);
        g_variant_get(params, "(o&s)", &agent, &capability);
        g_assert_cmpstr(capability, ==, ds4 ? "NoInputNoOutput" : "KeyboardDisplay");
        if (!strcmp(scenario->method, "RegisterAgent")) {
            connection_reply(0, NULL);
            replied = true;
        }
    } else if (!strcmp(method, "UnregisterAgent")) {
        const char *registered;
        g_variant_get(params, "(&o)", &registered);
        g_assert_cmpstr(registered, ==, agent);
        g_clear_pointer(&agent, g_free);
    } else if (!strcmp(method, "Pair")) {
        g_assert_nonnull(agent);
        g_assert_cmpstr(scenario->method, !=, "RegisterAgent");
        if (!ds4 && scenario->kind == PAIR_NONE && !strcmp(scenario->device, DEVICE)) {
            if (scenario->answer) g_dbus_method_invocation_return_value(inv, NULL);
            else {
                g_autofree char *name = g_strconcat("org.bluez.Error.", scenario->method, NULL);
                g_dbus_method_invocation_return_dbus_error(inv, name, "Pairing stopped");
            }
            replied = true;
            return;
        }
        pair = inv;
        GVariant *args;
        if (!strcmp(scenario->method, "RequestConfirmation"))
            args = g_variant_new("(ou)", scenario->device, 1234u);
        else if (!strcmp(scenario->method, "AuthorizeService"))
            args = g_variant_new("(os)", scenario->device, ds4->uuid);
        else if (!strcmp(scenario->method, "DisplayPinCode"))
            args = g_variant_new("(os)", scenario->device, "004200");
        else if (!strcmp(scenario->method, "DisplayPasskey"))
            args = g_variant_new("(ouq)", scenario->device, 321u, (guint16)2);
        else args = g_variant_new("(o)", scenario->device);
        GDBusConnection *caller = ds4 && ds4->wrong_sender ? other_bus : bus;
        g_dbus_connection_call(caller, sender, agent, "org.bluez.Agent1", scenario->method,
                               args, NULL, G_DBUS_CALL_FLAGS_NONE, 5000, NULL, agent_reply, NULL);
        return; /* Hold Pair open while BlueZ awaits the Agent1 callback. */
    } else {
        g_assert_cmpstr(method, ==, "CancelPairing");
        if (pair) g_dbus_method_invocation_return_dbus_error(pair,
            "org.bluez.Error.AuthenticationCanceled", "Pairing canceled");
        pair = NULL;
    }
    g_dbus_method_invocation_return_value(inv, NULL);
}

static gpointer worker(gpointer client)
{
    char message[64] = {0};
    success = ds4 ? pair_agent_ds4(client, DEVICE, message, sizeof(message))
                  : pair_agent_run(client, DEVICE, message, sizeof(message));
    if (!strcmp(scenario->method, "AuthenticationTimeout"))
        g_assert_cmpstr(message, ==, "Pairing timed out");
    else if (!scenario->answer)
        g_assert_cmpstr(message, ==, "Pairing cancelled");
    else g_assert_cmpstr(message, ==, "");
    g_atomic_int_set(&done, 1);
    return NULL;
}

static void exercise(GDBusConnection *client)
{
    bool answered = false;
    replied = false;
    pair_agent_reset();
    g_atomic_int_set(&done, 0);
    GThread *thread = g_thread_new("pair", worker, client);
    gint64 deadline = g_get_monotonic_time() + 8 * G_TIME_SPAN_SECOND;
    while (!g_atomic_int_get(&done) || !replied) {
        g_assert_true(g_get_monotonic_time() < deadline);
        g_main_context_iteration(NULL, FALSE);
        struct pair_prompt p = connection_prompt();
        if (!answered && p.kind != PAIR_NONE) {
            g_assert_cmpint(p.kind, ==, scenario->kind);
            if (p.kind == PAIR_DISPLAY) {
                g_assert_cmpstr(p.code, ==, scenario->answer);
                if (!strcmp(scenario->method, "DisplayPasskey"))
                    g_assert_cmpuint(p.entered, ==, 2);
            } else {
                if (p.kind == PAIR_COMPARE) g_assert_cmpstr(p.code, ==, "001234");
                else g_assert_cmpstr(p.code, ==, "");
                connection_reply(p.id, scenario->answer);
            }
            answered = true;
        }
        /* On a keyboard the user enters the displayed code on the peer. */
        if (pair && scenario->kind == PAIR_DISPLAY && answered && replied) {
            g_dbus_method_invocation_return_value(pair, NULL);
            pair = NULL;
        }
        g_usleep(1000);
    }
    g_thread_join(thread);
    g_assert_cmpint(answered, ==, scenario->kind != PAIR_NONE);
    g_assert_cmpint(success, ==, scenario->answer != NULL);
    g_assert_cmpint(connection_prompt().kind, ==, PAIR_NONE);
    g_assert_null(agent);
}

static GDBusConnection *connect_test_bus(GTestDBus *test)
{
    g_autoptr(GError) error = NULL;
    GDBusConnection *conn = g_dbus_connection_new_for_address_sync(
        g_test_dbus_get_bus_address(test), G_DBUS_CONNECTION_FLAGS_AUTHENTICATION_CLIENT |
        G_DBUS_CONNECTION_FLAGS_MESSAGE_BUS_CONNECTION, NULL, NULL, &error);
    g_assert_no_error(error);
    g_assert_nonnull(conn);
    return conn;
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_autoptr(GTestDBus) test = g_test_dbus_new(G_TEST_DBUS_NONE);
    g_test_dbus_up(test);
    g_autoptr(GDBusConnection) bluez = connect_test_bus(test);
    g_autoptr(GDBusConnection) client = connect_test_bus(test);
    g_autoptr(GDBusConnection) other = connect_test_bus(test);
    g_autoptr(GVariant) name = g_dbus_connection_call_sync(bluez, "org.freedesktop.DBus",
        "/org/freedesktop/DBus", "org.freedesktop.DBus", "RequestName",
        g_variant_new("(su)", "org.bluez", 0u), G_VARIANT_TYPE("(u)"), 0, 5000, NULL, NULL);
    g_assert_nonnull(name);
    g_autoptr(GDBusNodeInfo) info = g_dbus_node_info_new_for_xml(xml, NULL);
    const GDBusInterfaceVTable vtable = {.method_call = bluez_call};
    g_assert_cmpuint(g_dbus_connection_register_object(bluez, "/org/bluez", info->interfaces[0],
        &vtable, NULL, NULL, NULL), !=, 0);
    g_assert_cmpuint(g_dbus_connection_register_object(bluez, DEVICE, info->interfaces[1],
        &vtable, other, NULL, NULL), !=, 0);
    for (size_t i = 0; i < G_N_ELEMENTS(cases); i++) {
        scenario = &cases[i];
        g_test_message("%s (%s)", scenario->method, !strcmp(scenario->device, OTHER) ?
                       "wrong device" : scenario->answer ? "accept" : "stop");
        exercise(client);
    }
    for (size_t i = 0; i < G_N_ELEMENTS(ds4_cases); i++) {
        ds4 = &ds4_cases[i];
        scenario = &ds4->request;
        g_test_message("DS4 %s %s (%s)", scenario->method, ds4->uuid ? ds4->uuid : "",
                       ds4->wrong_sender ? "wrong sender" :
                       !strcmp(scenario->device, OTHER) ? "wrong device" :
                       scenario->answer ? "accept" : "reject");
        exercise(client);
    }
    g_dbus_connection_close_sync(other, NULL, NULL);
    g_dbus_connection_close_sync(client, NULL, NULL);
    g_dbus_connection_close_sync(bluez, NULL, NULL);
    g_test_dbus_down(test);
    return 0;
}
