#include "battery.h"
#include <stdio.h>
#include <string.h>

#define SET(dst, ...) snprintf(dst, sizeof(dst), __VA_ARGS__)
#define NA BATTERY_MISSING
enum { LOW = 15, CRITICAL = 8, HYSTERESIS = 3 };

static struct battery_sample reading;
static int notified_pid, notified_stage;

#ifdef WB_PC
/* Emulate readings from the handheld gauge, never the PC's battery. */
static const struct battery_sample demo[] = {
    {78, 3950, -322, -1272, 98, 1529, 1960, FLOW_DISCHARGING, GAUGE_SIMULATED},
    {45, 3810,  481,  1833, 98,  882, 1960, FLOW_CHARGING,    GAUGE_SIMULATED},
    {15, 3560, -391, -1392, 98,  294, 1960, FLOW_DISCHARGING, GAUGE_SIMULATED},
    { 8, 3410, -410, -1398, 98,  157, 1960, FLOW_DISCHARGING, GAUGE_SIMULATED},
    { 8, 3540,  530,  1876, 98,  157, 1960, FLOW_CHARGING,    GAUGE_SIMULATED},
    {-1, NA, NA, NA, NA, NA, NA, FLOW_UNKNOWN, GAUGE_SIMULATED}
};
static unsigned scene;
#endif

bool battery_tick(void)
{
    struct battery_sample next;
#ifdef WB_PC
    next = demo[scene];
#else
    board_power_sample(&next);
#endif
    if (next.flow == FLOW_CHARGING || next.soc >= LOW + HYSTERESIS)
        notified_stage = 0;
    else if (next.soc >= CRITICAL + HYSTERESIS && notified_stage > 1)
        notified_stage = 1;
    bool changed = memcmp(&next, &reading, sizeof(next)) != 0;
    reading = next;
    return changed;
}

void battery_init(void)
{
#ifdef WB_PC
    scene = 0;
#endif
    notified_pid = notified_stage = 0;
    battery_tick();
}

int battery_level(void) { return reading.soc; }

bool battery_low(void)
{
    return reading.soc >= 0 && reading.soc <= LOW && reading.flow == FLOW_DISCHARGING;
}

/* Notify once per running game and threshold. A failed read never causes
 * a pause or rearms a notification already acknowledged by the player. */
bool battery_warning_due(int game_pid)
{
    if (game_pid <= 1 || !battery_low()) return false;
    int stage = reading.soc <= CRITICAL ? 2 : 1;
    if (game_pid == notified_pid && stage <= notified_stage) return false;
    notified_stage = stage;
    notified_pid = game_pid;
    return true;
}

void battery_key(enum key key)
{
#ifdef WB_PC
    unsigned n = sizeof(demo)/sizeof(demo[0]);
    if (key == WB_LEFT || key == WB_RIGHT) {
        scene = (scene + (key == WB_LEFT ? n-1 : 1)) % n;
        battery_tick();
    }
#endif
    if (key == WB_A) battery_tick();
}

static void metric(struct view *v, int row, const char *label, int value, const char *unit)
{
    SET(v->lines[row], "%s", label);
    if (value == NA) SET(v->cards[row].detail, "--");
    else SET(v->cards[row].detail, "%d%s%s", value, unit[0] == '%' ? "" : " ", unit);
}

void battery_view(struct view *v)
{
    static const char *const source[] = {"No gauge", "STM32 PMHID", "Linux battery", "Simulated"};
    static const char *const state[] = {"Status unknown", "Charging", "Discharging", "Idle", "Full"};
    v->selected = -1;
    SET(v->title, "Battery");
    SET(v->subtitle, "%s    /    %s", source[reading.source], state[reading.flow]);
    metric(v, 0, "Charge", reading.soc < 0 ? NA : reading.soc, "%");
    metric(v, 1, "Voltage", reading.voltage_mv, "mV");
    metric(v, 2, "Current", reading.current_ma, "mA");
    metric(v, 3, "Power", reading.power_mw, "mW");
    metric(v, 4, "Health", reading.health, "%");
    metric(v, 5, "Remaining", reading.remaining_mah, "mAh");
    metric(v, 6, "Full capacity", reading.full_mah, "mAh");
    SET(v->lines[7], "Save reminders at %d%% and %d%%", LOW, CRITICAL);
    if (battery_low()) {
        SET(v->lines[8], "%s", reading.soc <= CRITICAL ? "Critical battery" : "Low battery");
        SET(v->lines[9], "Save now and connect power");
    } else if (reading.soc < 0 || reading.flow == FLOW_UNKNOWN)
        SET(v->lines[9], "Save reminders need battery data");
    else SET(v->lines[9], "Updates every 5 seconds");
#ifdef WB_PC
    SET(v->hint, "Left / Right   Change sample       B   Back");
#else
    SET(v->hint, "A   Refresh       B   Back");
#endif
}
