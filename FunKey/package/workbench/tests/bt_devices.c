/* Synthetic BlueZ property snapshots and a temporary opt-in file only. */
#include "bt_devices.h"
#include <glib/gstdio.h>

#define ADDRESS "55:55:55:55:55:55"
#define OBJECT BT_ADAPTER "/dev_01_02_03_04_05_06"
#define DS4_ID "usb:v054Cp05C4d0100"

static struct peer device(GKeyFile *prefs, bool paired, bool trusted, bool connected,
                          bool blocked, guint8 percent)
{
    g_autoptr(GVariant) objects = g_variant_ref_sink(g_variant_new_parsed(
        "{objectpath '" BT_ADAPTER "': {'" BT_ADAPTER_IFACE "': {'Powered': <true>}},"
        " objectpath '" OBJECT "': {'" BT_DEVICE_IFACE "': {"
        " 'Address': <'" ADDRESS "'>, 'Alias': <'Pad'>, 'Paired': <%b>, 'Trusted': <%b>,"
        " 'Connected': <%b>, 'Blocked': <%b>}, 'org.bluez.Battery1': {'Percentage': <%y>}}}",
        paired, trusted, connected, blocked, percent));
    struct connections snapshot = {0};
    bt_snapshot(&snapshot, objects, prefs);
    g_assert_true(snapshot.powered);
    g_assert_cmpint(snapshot.count, ==, 1);
    g_assert_cmpstr(snapshot.peers[0].device_path, ==, OBJECT);
    g_assert_cmpstr(snapshot.peers[0].address, ==, ADDRESS);
    return snapshot.peers[0];
}

static bool identity(const char *name, const char *id, guint32 device_class,
                     guint16 appearance, bool discovery)
{
    g_autoptr(GVariant) props = g_variant_ref_sink(g_variant_new_parsed(
        "{'Alias': <'Wireless Controller'>, 'Name': <%s>, 'Modalias': <%s>,"
        " 'Class': <%u>, 'Appearance': <%q>}", name, id, device_class, appearance));
    return bt_ds4_identity(props, discovery);
}

static void ds4_identity(void)
{
    const char *name = "Wireless Controller";
    g_assert_true(identity("Pad", DS4_ID, 0, 0, false));
    g_assert_true(identity("Pad", "usb:v054cp09ccd0100", 0, 0, false));
    g_assert_true(identity("Pocket 74 DS4", "", 0, 0x03c4, false));
    g_assert_false(identity("Pocket 74 DS4", "usb:v1234p05C4d0100", 0, 0x03c4, true));
    g_assert_false(identity("Pocket 74 DS4", "", 0, 0, true));
    /* Only discovery may use the remote name and gamepad class before SDP. */
    g_assert_true(identity(name, "", 0x2508, 0, true));
    g_assert_false(identity(name, "", 0x2508, 0, false));
    g_assert_false(identity(name, "", 0x2540, 0, true));
    g_assert_false(identity("Other", "", 0x2508, 0, true)); /* Alias alone. */
    g_assert_false(identity(name, "usb:v1234p05C4d0100", 0x2508, 0, true));
    g_assert_false(identity(name, "usb:v054Cp0CE6d0100", 0x2508, 0, true));
    g_assert_false(identity(name, "usb:v054Cp05C4d01ZZ", 0x2508, 0, true));
    g_assert_false(identity(name, DS4_ID "0", 0x2508, 0, true));
    g_autoptr(GVariant) unresolved = g_variant_ref_sink(g_variant_new_parsed(
        "{'Modalias': <'" DS4_ID "'>, 'ServicesResolved': <false>,"
        " 'UUIDs': <['00001124-0000-1000-8000-00805f9b34fb']>}"));
    g_assert_false(bt_ds4_hid(unresolved));
    g_autoptr(GVariant) audio = g_variant_ref_sink(g_variant_new_parsed(
        "{'Name': <'Pocket 74 DS4'>, 'Appearance': <uint16 0x03c4>, 'ServicesResolved': <true>,"
        " 'UUIDs': <['0000110b-0000-1000-8000-00805f9b34fb']>}"));
    g_assert_false(bt_ds4_hid(audio));
    g_autoptr(GVariant) hogp = g_variant_ref_sink(g_variant_new_parsed(
        "{'Name': <'Pocket 74 DS4'>, 'Appearance': <uint16 0x03c4>, 'ServicesResolved': <true>,"
        " 'UUIDs': <['00001812-0000-1000-8000-00805F9B34FB']>}"));
    g_assert_true(bt_ds4_hid(hogp));
    g_autoptr(GVariant) classic = g_variant_ref_sink(g_variant_new_parsed(
        "{'Modalias': <'" DS4_ID "'>, 'ServicesResolved': <true>,"
        " 'UUIDs': <['00001124-0000-1000-8000-00805f9b34fb']>}"));
    g_assert_true(bt_ds4_hid(classic));
}

enum { SEEN = 1, BONDED = 2, TRUSTED = 4, BLOCKED = 8, CONNECTED = 16 };

static struct peer controller(GKeyFile *prefs, const char *id, unsigned flags)
{
    GVariantDict props;
    g_variant_dict_init(&props, NULL);
    g_variant_dict_insert(&props, "Address", "s", ADDRESS);
    g_variant_dict_insert(&props, "Name", "s", "Wireless Controller");
    g_variant_dict_insert(&props, "Class", "u", 0x2508u);
    if (id) g_variant_dict_insert(&props, "Modalias", "s", id);
    if (flags & SEEN) g_variant_dict_insert(&props, "RSSI", "n", -50);
    g_variant_dict_insert(&props, "Paired", "b", !!(flags & BONDED));
    g_variant_dict_insert(&props, "Trusted", "b", !!(flags & TRUSTED));
    g_variant_dict_insert(&props, "Blocked", "b", !!(flags & BLOCKED));
    g_variant_dict_insert(&props, "Connected", "b", !!(flags & CONNECTED));
    g_autoptr(GVariant) objects = g_variant_ref_sink(g_variant_new_parsed(
        "{objectpath '" OBJECT "': {'" BT_DEVICE_IFACE "': %@a{sv},"
        " 'org.bluez.Battery1': {'Percentage': <byte 80>}}}", g_variant_dict_end(&props)));
    struct connections snapshot = {0};
    bt_snapshot(&snapshot, objects, prefs);
    g_assert_cmpint(snapshot.count, ==, 1);
    return snapshot.peers[0];
}

static void ds4_preferences(const char *file)
{
    g_autoptr(GKeyFile) prefs = bt_profiles_load(file);
    struct peer p = controller(prefs, NULL, SEEN);
    g_assert_true(p.ds4_candidate);
    g_assert_false(p.ds4);
    g_assert_false(p.auto_connect);
    g_assert_false(controller(prefs, DS4_ID, 0).ds4_candidate); /* Stale, no RSSI. */
    g_assert_false(controller(prefs, DS4_ID, SEEN | BLOCKED).ds4_candidate);
    g_assert_false(controller(prefs, "usb:v1234p05C4d0100", SEEN).ds4_candidate);
    p = controller(prefs, DS4_ID, SEEN);
    g_assert_true(p.ds4 && p.ds4_candidate);
    g_assert_false(p.auto_connect);
    unsigned saved = BONDED | TRUSTED;
    p = controller(prefs, DS4_ID, saved | SEEN);
    g_assert_true(p.ds4 && !p.ds4_candidate && should_reconnect(&p));
    g_assert_false(controller(prefs, NULL, saved | SEEN).auto_connect);
    g_assert_false(controller(prefs, DS4_ID, BONDED).auto_connect);
    g_assert_false(controller(prefs, DS4_ID, TRUSTED).auto_connect);
    g_assert_false(controller(NULL, DS4_ID, saved).auto_connect); /* Unreadable preferences. */
    p = controller(prefs, DS4_ID, saved | BLOCKED);
    g_assert_false(should_reconnect(&p));
    p = controller(prefs, DS4_ID, saved | CONNECTED);
    g_assert_false(should_reconnect(&p));

    /* An explicit off persists across restarts. Forgetting clears the override. */
    g_assert_false(bt_profiles_set_auto(file, "invalid", false));
    g_assert_true(bt_profiles_set_auto(file, ADDRESS, false));
    g_autoptr(GKeyFile) off = bt_profiles_load(file);
    g_assert_nonnull(off);
    g_assert_false(bt_profiles_any(off));
    g_assert_false(controller(off, DS4_ID, saved).auto_connect);
    g_assert_true(bt_profiles_set_auto(file, ADDRESS, true));
    g_autoptr(GKeyFile) on = bt_profiles_load(file);
    g_assert_true(bt_profiles_any(on));
    p = controller(on, DS4_ID, saved);
    g_assert_true(should_reconnect(&p));
    g_assert_true(bt_profiles_set_auto(file, ADDRESS, false));
    g_assert_true(bt_profiles_update(file, ADDRESS, false));
    g_autoptr(GKeyFile) cleared = bt_profiles_load(file);
    g_assert_true(controller(cleared, DS4_ID, saved).auto_connect);
}

static void authorization(void)
{
    g_autofree char *path = bt_info_path("AA:BB:CC:DD:EE:FF", ADDRESS);
    g_assert_nonnull(path);
    g_assert_null(bt_info_path("../../", ADDRESS));
    g_assert_null(bt_info_path(ADDRESS, "../"));
    struct request r = {.op=AUTO_RECONNECT, .enable=true, .target={.saved=true, .address=ADDRESS}};
    g_autoptr(GVariant) props = g_variant_ref_sink(g_variant_new_parsed(
        "{'Address': <'" ADDRESS "'>, 'Paired': <true>, 'Trusted': <false>}"));
    g_assert_false(bt_can_update(&r, props));
    r.op = TRUST_DEVICE;
    g_assert_true(bt_can_update(&r, props));
    g_autoptr(GVariant) unpaired = g_variant_ref_sink(g_variant_new_parsed(
        "{'Address': <'" ADDRESS "'>, 'Paired': <false>}"));
    g_autoptr(GVariant) blocked = g_variant_ref_sink(g_variant_new_parsed(
        "{'Address': <'" ADDRESS "'>, 'Paired': <true>, 'Blocked': <true>}"));
    g_assert_false(bt_can_update(&r, unpaired));
    g_assert_false(bt_can_update(&r, blocked));
    r.target.address[0] = '1'; /* Stale selection. */
    g_assert_false(bt_can_update(&r, props));
    g_assert_false(bt_can_update(&r, NULL));
}

static void preferences(void)
{
    g_autofree char *dir = g_dir_make_tmp("bt-profiles-XXXXXX", NULL);
    g_assert_nonnull(dir);
    g_autofree char *file = g_build_filename(dir, "prefs", NULL);
    g_autoptr(GKeyFile) empty = bt_profiles_load(file);
    g_assert_false(bt_profiles_any(empty));
    struct peer p = device(empty, true, true, false, false, 23);
    g_assert_false(p.auto_connect);
    g_assert_false(should_reconnect(&p));
    g_assert_false(bt_profiles_update(file, "bad-address", true));
    g_assert_true(bt_profiles_update(file, ADDRESS, true));
    g_autoptr(GKeyFile) opt_in = bt_profiles_load(file);
    g_assert_true(bt_profiles_any(opt_in));
    p = device(opt_in, true, true, false, false, 23);
    g_assert_true(should_reconnect(&p));
    g_assert_false(p.battery_valid);
    bt_pause(ADDRESS, true);
    p = device(opt_in, true, true, false, false, 23);
    g_assert_false(should_reconnect(&p));
    bt_resume_all();
    p = device(opt_in, true, true, false, false, 23);
    g_assert_true(should_reconnect(&p));
    p = device(opt_in, true, false, false, false, 23);
    g_assert_false(should_reconnect(&p));
    p = device(opt_in, false, true, false, false, 23);
    g_assert_false(should_reconnect(&p));
    p = device(opt_in, true, true, false, true, 23);
    g_assert_false(should_reconnect(&p));
    p = device(opt_in, true, true, true, false, 23);
    g_assert_false(should_reconnect(&p));
    g_assert_true(p.battery_valid);
    g_assert_cmpuint(p.battery, ==, 23);
    g_assert_true(device(opt_in, true, true, true, false, 0).battery_valid);
    g_assert_true(device(opt_in, true, true, true, false, 100).battery_valid);
    g_assert_false(device(opt_in, true, true, true, false, 101).battery_valid);
    g_assert_true(bt_profiles_update(file, ADDRESS, false));
    g_autoptr(GKeyFile) disabled = bt_profiles_load(file);
    g_assert_false(bt_profiles_any(disabled));
    ds4_preferences(file);
    g_assert_true(g_file_set_contents(file, "corrupt", -1, NULL));
    g_assert_null(bt_profiles_load(file));
    g_assert_false(bt_profiles_update(file, ADDRESS, true));
    g_assert_cmpint(g_unlink(file), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int main(void)
{
    ds4_identity();
    authorization();
    preferences();
    return 0;
}
