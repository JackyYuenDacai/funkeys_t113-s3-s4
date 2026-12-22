#ifndef WB_TOOLBOX_H
#define WB_TOOLBOX_H

#include "wb.h"
#include "theme.h"

/* Column-major. Touch, keyboard navigation and paint use the same order. */
enum { TOOL_ROWS = 5, TOOL_COLUMNS = 3, TOOL_COUNT = TOOL_ROWS * TOOL_COLUMNS };
static const struct {
    enum page page;
    const char *label;
    enum icon icon;
} toolbox[] = {
    {PAGE_CAN, "CAN Debug", SCOPE},
    {PAGE_SERIAL, "Serial Debug", CONSOLE},
    {PAGE_I2C, "I2C Tools", CHIP},
    {PAGE_GPIO, "GPIO", PINS},
    {PAGE_LOGS, "Logs", DOCUMENT},

    {PAGE_RECORDER, "Data recorder", SAVE},
    {PAGE_DASHBOARD, "CAN dashboard", PULSE},
    {PAGE_MODBUS, "Modbus RTU", LAYERS},
    {PAGE_USB_EXPLORER, "USB devices", USB},
    {PAGE_PLOTTER, "Signal plotter", SCOPE},

    {PAGE_DISPLAY, "Boot display", SCREEN},
    {PAGE_SYSTEM, "System info", INFO},
    {PAGE_COLORS, "Color bars", COLORS},
    {PAGE_BUTTONS, "Button test", PAD},
    {PAGE_SETTINGS, "Settings", SLIDERS}
};
_Static_assert(sizeof toolbox / sizeof toolbox[0] == TOOL_COUNT, "incomplete Toolbox grid");
#endif
