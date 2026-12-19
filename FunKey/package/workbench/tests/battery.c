#include "battery.h"
#undef NDEBUG
#include <assert.h>
#include <string.h>

static struct view screen(void)
{
    struct view v = {0};
    battery_view(&v);
    return v;
}

int main(void)
{
    battery_init();
    assert(battery_level() == 78 && !battery_low());
    assert(!battery_tick() && !battery_warning_due(42));
    struct view v = screen();
    assert(strstr(v.subtitle, "Discharging"));
    assert(!strcmp(v.cards[0].detail, "78%"));
    assert(!strcmp(v.cards[1].detail, "3950 mV"));
    assert(!strcmp(v.cards[2].detail, "-322 mA"));
    assert(!strcmp(v.cards[3].detail, "-1272 mW"));
    assert(!strcmp(v.cards[4].detail, "98%"));
    assert(!strcmp(v.cards[5].detail, "1529 mAh"));
    assert(!strcmp(v.cards[6].detail, "1960 mAh"));

    battery_key(WB_RIGHT);
    assert(strstr(screen().subtitle, "Charging"));
    assert(!battery_low() && !battery_warning_due(42));
    battery_key(WB_RIGHT);
    assert(battery_level() == 15 && battery_low());
    assert(strstr(screen().lines[9], "Save now"));
    assert(!battery_warning_due(-1) && !battery_warning_due(1));
    assert(battery_warning_due(42));
    battery_key(WB_A);
    assert(!battery_warning_due(42));
    assert(battery_warning_due(43)); /* A different emulator. */
    battery_key(WB_RIGHT);
    assert(battery_level() == 8 && battery_low());
    assert(battery_warning_due(43) && !battery_warning_due(43));
    assert(strstr(screen().lines[8], "Critical"));

    /* Reaching 15% again rearms only the second reminder. */
    battery_key(WB_LEFT);
    assert(!battery_warning_due(43));
    battery_key(WB_RIGHT);
    assert(battery_warning_due(43));
    battery_key(WB_RIGHT); /* Charging at 8%. */
    assert(!battery_low() && !battery_warning_due(43));
    battery_key(WB_LEFT);
    assert(battery_warning_due(43));

    battery_key(WB_RIGHT);
    battery_key(WB_RIGHT);
    assert(battery_level() == -1 && !battery_low() && !battery_warning_due(43));
    v = screen();
    for (int i = 0; i < 7; ++i) assert(!strcmp(v.cards[i].detail, "--"));
    battery_key(WB_RIGHT);
    assert(battery_level() == 78);
    return 0;
}
