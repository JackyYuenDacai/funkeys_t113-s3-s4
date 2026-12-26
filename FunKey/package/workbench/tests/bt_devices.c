/* Synthetic BlueZ property snapshots and a temporary opt-in file only. */
#include "bt_devices.h"
#include <glib/gstdio.h>

#define ADDRESS "55:55:55:55:55:55"
#define OBJECT BT_ADAPTER "/dev_01_02_03_04_05_06"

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
    g_assert_true(g_file_set_contents(file, "corrupt", -1, NULL));
    g_assert_null(bt_profiles_load(file));
    g_assert_false(bt_profiles_update(file, ADDRESS, true));
    g_assert_cmpint(g_unlink(file), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

int main(void)
{
    authorization();
    preferences();
    return 0;
}
