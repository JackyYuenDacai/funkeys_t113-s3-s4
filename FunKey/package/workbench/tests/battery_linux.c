/* Redirect both PMHID nodes and generic power_supply attributes into an
 * isolated working directory. No system battery or I2C device is used. */
#define _POSIX_C_SOURCE 200809L
#undef NDEBUG
#include <assert.h>
#include <sys/stat.h>
#define WB_GAUGE_ROOT "."
#include "../src/status_linux.c"
#include "../src/battery.c"

static void put(const char *path, const char *value)
{
    FILE *f = fopen(path, "w");
    assert(f && fprintf(f, "%s\n", value) > 0 && !fclose(f));
}

int main(void)
{
    char dir[] = "/tmp/wb-battery-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    const char *dirs[] = {"dev", "sys", "sys/class", SUPPLIES, SUPPLIES "/bat"};
    size_t n = sizeof(dirs) / sizeof(*dirs);
    for (size_t i = 0; i < n; ++i) assert(!mkdir(dirs[i], 0700));

    /* A wireless gamepad must never cause a low system battery alert. */
    const char *fields[][2] = {
        {"type", "Battery"}, {"scope", "Device"}, {"present", "1"},
        {"capacity", "10"}, {"status", "Discharging"}, {"voltage_now", "3650000"},
        {"current_now", "-312000"}, {"power_now", "-1138800"}, {"charge_now", "180000"},
        {"charge_full", "1800000"}, {"charge_full_design", "2000000"}
    };
    char file[128];
    for (size_t i = 0; i < sizeof(fields)/sizeof(*fields); ++i) {
        snprintf(file, sizeof(file), SUPPLIES "/bat/%s", fields[i][0]);
        put(file, fields[i][1]);
    }
    battery_init();
    assert(battery_level() == -1 && !battery_low());
    assert(controller_battery() == -1);
    assert(!unlink(SUPPLIES "/bat/scope"));
    assert(!battery_tick() && battery_level() == -1);
    put(SUPPLIES "/bat/scope", "Device");

    /* Only an identified controller can supply the gamepad percentage. */
    #define PAD SUPPLIES "/sony_controller_battery_01"
    assert(!mkdir(PAD, 0700));
    put(PAD "/type", "Battery");
    put(PAD "/capacity", "10");
    assert(controller_battery() == 10 && !battery_tick() && !battery_warning_due(42));
    put(PMHID "soc", "100");
    put(PMHID "power", "-800");
    assert(battery_tick() && battery_level() == 100 && !battery_warning_due(42));
    assert(controller_battery() == 10);
    assert(!mkdir(SUPPLIES "/bat/device", 0700));
    assert(!mkdir(SUPPLIES "/bat/device/input", 0700));
    assert(!mkdir(SUPPLIES "/bat/device/input/input6", 0700));
    put(SUPPLIES "/bat/device/input/input6/js0", "");
    put(SUPPLIES "/bat/capacity", "3");
    assert(controller_battery() == 3 && !battery_tick() && !battery_warning_due(42));
    assert(!unlink(SUPPLIES "/bat/device/input/input6/js0"));
    assert(!rmdir(SUPPLIES "/bat/device/input/input6"));
    assert(!rmdir(SUPPLIES "/bat/device/input"));
    assert(!rmdir(SUPPLIES "/bat/device"));
    put(SUPPLIES "/bat/capacity", "10");
    assert(controller_battery() == 10);
    put(PAD "/capacity", "0");
    assert(controller_battery() == 0 && !battery_low());
    put(PAD "/capacity", "101");
    assert(controller_battery() == -1);
    put(PAD "/capacity", "10bad");
    assert(controller_battery() == -1);
    put(PAD "/capacity", "20");
    put(PAD "/present", "0");
    assert(controller_battery() == -1);
    assert(!unlink(PAD "/present") && !unlink(PAD "/capacity") && !unlink(PAD "/type"));
    assert(!rmdir(PAD) && controller_battery() == -1);
    assert(!unlink(PMHID "soc") && !unlink(PMHID "power"));
    #undef PAD

    put(SUPPLIES "/bat/scope", "System");
    assert(battery_tick() && battery_level() == 10 && battery_low());
    struct battery_sample s;
    board_power_sample(&s);
    assert(s.source == GAUGE_LINUX && s.voltage_mv == 3650);
    assert(s.current_ma == -312 && s.power_mw == -1138);
    assert(s.remaining_mah == 180 && s.full_mah == 1800 && s.health == 90);
    put(SUPPLIES "/bat/status", "Charging");
    assert(battery_tick() && !battery_low());
    put(SUPPLIES "/bat/present", "0");
    assert(battery_tick() && battery_level() == -1);

    put(SUPPLIES "/bat/present", "1");
    put(PMHID "soc", "13");
    put(PMHID "power", "-1212");
    put(PMHID "current", "-336");
    put(PMHID "voltage", "3607");
    put(PMHID "soh", "99");
    board_power_sample(&s);
    assert(s.source == GAUGE_PMHID && s.soc == 13 && s.health == 99);
    assert(s.voltage_mv == 3607 && s.power_mw == -1212 && s.current_ma == -336);
    assert(s.full_mah == BATTERY_MISSING && s.remaining_mah == BATTERY_MISSING);
    assert(battery_tick() && battery_warning_due(101));
    put(PMHID "soc", "4garbage");
    put(PMHID "soh", "255");
    assert(battery_tick() && battery_level() == -1 && !battery_low());
    board_power_sample(&s);
    assert(s.health == BATTERY_MISSING);
    put(PMHID "soc", "13");
    assert(battery_tick() && battery_low() && !battery_warning_due(101));
    put(PMHID "power", "65535"); /* Invalid signed word, not a discharge. */
    assert(battery_tick() && !battery_low());
    put(PMHID "power", "0");
    assert(battery_tick() && !battery_low());
    put(PMHID "power", "-1");
    assert(battery_tick() && battery_low() && !battery_warning_due(101));
    put(PMHID "soc", "18");
    assert(battery_tick() && !battery_warning_due(101));
    put(PMHID "soc", "15");
    assert(battery_tick() && battery_warning_due(101));

    assert(!unlink(PMHID "soc") && !unlink(PMHID "soh") && !unlink(PMHID "power"));
    assert(!unlink(PMHID "current") && !unlink(PMHID "voltage"));
    for (size_t i = 0; i < sizeof(fields)/sizeof(*fields); ++i) {
        snprintf(file, sizeof(file), SUPPLIES "/bat/%s", fields[i][0]);
        assert(!unlink(file));
    }
    while (n) assert(!rmdir(dirs[--n]));
    assert(!chdir("/") && !rmdir(dir));
    return 0;
}
