#ifndef T113_BATTERY_H
#define T113_BATTERY_H

#include "wb.h"
#include <limits.h>

/* Unlike zero, INT_MIN cannot be a valid signed 16-bit PMHID reading. */
#define BATTERY_MISSING INT_MIN
enum power_flow { FLOW_UNKNOWN, FLOW_CHARGING, FLOW_DISCHARGING, FLOW_IDLE, FLOW_FULL };
enum gauge { GAUGE_MISSING, GAUGE_PMHID, GAUGE_LINUX, GAUGE_SIMULATED };
struct battery_sample {
    int soc, voltage_mv, current_ma, power_mw, health, remaining_mah, full_mah;
    enum power_flow flow;
    enum gauge source;
};
void board_power_sample(struct battery_sample *sample);

void battery_init(void);
bool battery_tick(void);
int battery_level(void);
bool battery_low(void);
bool battery_warning_due(int game_pid);
void battery_key(enum key key);
void battery_view(struct view *v);

#endif
