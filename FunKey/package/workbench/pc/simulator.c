#include "games.h"
#include "lvgl.h"
#include "shelf.h"
#include "battery.h"
#include "controller.h"
#include "utilities.h"
#include "recorder.h"
#include "record_storage.h"
#include "instruments.h"
#include "modbus.h"
#include "usb_explorer.h"

#include <stdio.h>
#include <string.h>

static bool testing;
static int launches;

const char *wb_library_directory(void)
{
    return testing ? NULL : "mock-sd/mnt/FunKey/workbench";
}

/* Always simulate. Never invoke a program from the sample card. */
int wb_play(const struct wb_emulator *emu, const char *rom, char *error, size_t size)
{
    if (!emu || !emu->available || !rom || strncmp(rom, "mock-sd/mnt/", 12)) {
        snprintf(error, size, "Invalid sample selection");
        return -1;
    }
    launches++;
    return 0;
}

static void discard(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *data)
{
    (void)area;
    (void)data;
    lv_disp_flush_ready(driver);
}

static void step(enum key key)
{
    wb_key(key);
    lv_tick_inc(160);
    wb_tick();
    lv_refr_now(NULL);
}

static int find_title(const struct view *view, const char *title)
{
    for (int i = 0; i < GAME_ROWS; i++)
        if (!strcmp(view->lines[i], title)) return i;
    return -1;
}

/* The CLI exercises the same hit testing, controller and LVGL drawing paths
 * as the device. It does not open a desktop window or touch real ports. */
static void tap(int x, int y)
{
    wb_tap(x, y);
    lv_tick_inc(160);
    wb_tick();
    lv_refr_now(NULL);
}

/* Both ports must keep receiving beyond the idle limit. A paused monitor
 * may sleep, and the first press must wake it without resuming capture. */
static bool check_capture(void)
{
    struct view v = {0};
    lv_tick_inc(31000);
    wb_tick();
    debug_view(&v);
    if (wb_sleeping() || strncmp(v.lines[9], "RX ", 3)) return false;
    char before[WB_COLS];
    strcpy(before, v.lines[9]);
    lv_tick_inc(1000);
    wb_tick();
    debug_view(&v);
    if (!strcmp(before, v.lines[9])) return false;
    step(WB_A);
    lv_tick_inc(31000);
    wb_tick();
    if (!wb_sleeping()) return false;
    step(WB_A);
    if (wb_sleeping() || debug_capturing()) return false;
    step(WB_A);
    return debug_capturing();
}

static int check_tools(void)
{
    struct view v = {0};
    wb_shortcut('P');
    tap(420, 1010); /* Enable 30-second idle sleep. */
    step(WB_B);
    tap(980, 65); /* Battery shortcut from Home */
    step(WB_RIGHT);
    step(WB_RIGHT);
    if (battery_level() != 15 || !battery_low()) return 20;
    step(WB_LEFT);
    step(WB_LEFT);
    if (battery_level() != 78 || battery_low()) return 21;
    step(WB_B);
    tap(780, 740); /* Settings */
    tap(780, 849); /* Controllers */
    tap(170, 303+5*86); /* Calibration */
    controller_view(&v);
    if (!strstr(v.title, "Calibrate")) return 22;
    step(WB_B); step(WB_B); step(WB_B);
    tap(755, 420); /* Utilities */
    tap(170, 510); /* Save manager */
    tap(170, 303);
    v = (struct view){0};
    utility_view(&v);
    if (!strstr(v.lines[9], "backed up and verified")) return 23;
    step(WB_A);
    v = (struct view){0};
    utility_view(&v);
    if (!strstr(v.lines[0], ".dss")) return 24;
    step(WB_B); step(WB_B); step(WB_B);
    tap(180, 740); /* Toolbox */
    tap(180, 505); /* Serial */
    step(WB_A);
    if (!check_capture()) return 30;
    step(WB_B);
    tap(160, 303+6*86); /* Timeline */
    v = (struct view){0};
    debug_view(&v);
    if (strcmp(v.title, "Serial timeline") || !strstr(v.lines[1], "RX")) return 25;
    step(WB_B); step(WB_B);
    tap(160, 303+7*86); /* Export */
    tap(160, 303+9*86); /* Disconnect */
    step(WB_B);
    tap(210, 340); /* CAN */
    step(WB_A);
    if (!check_capture()) return 31;
    step(WB_B);
    tap(160, 303+4*86); /* CAN activity */
    v = (struct view){0};
    debug_view(&v);
    if (strcmp(v.title, "CAN activity") || !v.highlight[1]) return 26;
    step(WB_B); step(WB_B);
    tap(160, 303+6*86);
    tap(160, 303+8*86);
    step(WB_B);
    char names[2][WB_COLS], lines[4][WB_COLS];
    if (wb_logs(names, 2) != 2 || !strstr(names[0], "can.csv") ||
        !strstr(names[1], "serial.csv")) return 27;
    if (wb_read_log(names[0], lines, 4) < 2 || !strstr(lines[0], "time,id")) return 28;
    if (wb_read_log(names[1], lines, 4) < 2 || !strstr(lines[0], "elapsed_ms")) return 29;
    return 0;
}

/* Exercise all five middle-column tiles through the real controller and
 * LVGL. Only the simulator's ports and its exclusively created CSV are used. */
static int check_instruments(void)
{
    wb_shortcut('H');
    step(WB_START);
    tap(540, 340);
    step(WB_A);
    if (!recorder_busy()) return 40;
    wb_system_menu();
    lv_tick_inc(31000);
    wb_tick();
    if (wb_sleeping() || !recorder_busy()) return 41;
    wb_system_menu();
    step(WB_START);
    tap(120, 389); /* Stop and flush the session. */
    const char *name = record_storage_name();
    if (recorder_busy() || !record_storage_valid_name(name)) return 42;
    char rows[32][WB_COLS], path[sizeof(RECORD_LOGS) + WB_COLS];
    int count = wb_read_log(name, rows, 32);
    bool can = false, serial = false, mark = false;
    for (int i = 0; i < count; i++) {
        if (strstr(rows[i], ",CAN,")) can = true;
        if (strstr(rows[i], ",SERIAL,")) serial = true;
        if (strstr(rows[i], ",MARK,")) mark = true;
    }
    snprintf(path, sizeof path, "%s/%s", RECORD_LOGS, name);
    if (remove(path) || !can || !serial || !mark) return 43;
    step(WB_B);

    tap(540, 510);
    step(WB_A);
    struct view v = {0};
    instruments_view(&v);
    if (!v.chart.is_gauge || !v.chart.count || strcmp(v.chart.name, "RPM")) return 44;
    tap(500, 650);
    if (instruments_busy()) return 45;
    step(WB_A); step(WB_RIGHT);
    v = (struct view){0};
    instruments_view(&v);
    if (strcmp(v.chart.name, "MotorTemp")) return 46;
    step(WB_B); step(WB_B);

    tap(540, 680);
    if (modbus_busy()) return 47;
    tap(180, 303 + 3*86); /* Two devices. Configure the second as FC04. */
    tap(180, 303 + 4*86);
    tap(180, 303 + 6*86);
    tap(180, 303 + 7*86);
    step(WB_UP); step(WB_A); /* Offset one. */
    if (modbus_busy()) return 47;
    tap(180, 303 + 9*86);
    if (!modbus_busy()) return 48;
    for (int i = 0; i < 10; ++i) { lv_tick_inc(30); wb_tick(); }
    v = (struct view){0};
    modbus_view(&v);
    if (!strstr(v.title, "live") || !strstr(v.lines[0], "0x0064") ||
        !strstr(v.lines[1], "0x04B2")) return 49;
    step(WB_A);
    v = (struct view){0};
    modbus_view(&v);
    if (!strstr(v.title, "FC04") || !strstr(v.lines[3], "00004")) return 49;
    step(WB_B);
    step(WB_B); step(WB_B);
    if (modbus_busy()) return 50;

    tap(540, 850);
    step(WB_A);
    v = (struct view){0};
    usb_explorer_view(&v);
    if (!strstr(v.subtitle, "0403") || !strstr(v.lines[5], "ttyUSB0")) return 51;
    step(WB_B); step(WB_B);

    tap(540, 1020);
    step(WB_A);
    v = (struct view){0};
    instruments_view(&v);
    if (!v.chart.count || v.chart.is_gauge || strcmp(v.chart.name, "Column 1")) return 52;
    step(WB_B);
    tap(200, 389); /* Change source from serial to CAN. */
    tap(200, 303);
    v = (struct view){0};
    instruments_view(&v);
    if (!v.chart.count || v.chart.is_gauge || strcmp(v.chart.name, "RPM")) return 53;
    step(WB_B); step(WB_B); step(WB_B);
    return 0;
}

/* CLI regression path, no window, real devices, preferences or child processes. */
int pc_self_test(void)
{
    testing = true;
    static lv_color_t pixels[1080 * 32];
    lv_disp_drv_t driver;
    lv_disp_draw_buf_t buf;
    lv_init();
    lv_disp_draw_buf_init(&buf, pixels, NULL, 1080 * 32);
    lv_disp_drv_init(&driver);
    driver.draw_buf = &buf;
    driver.hor_res = 1080;
    driver.ver_res = 1240;
    driver.flush_cb = discard;
    if (!lv_disp_drv_register(&driver)) return 2;
    wb_enable_touch();
    wb_init();
    int tools = check_tools();
    if (tools) return tools;
    step(WB_A); step(WB_A); /* CAN setup and simulated capture */
    step(WB_B); tap(210, 905); /* Save CAN log */
    char logs[2][WB_COLS];
    if (wb_logs(logs, 2) != 2 || !strstr(logs[0], "can.txt")) return 3;
    step(WB_DOWN); step(WB_A); step(WB_B);
    step(WB_B); step(WB_B);
    wb_tap(210, 420); /* Games */
    struct view v = {0};
    games_view(&v);
    if (find_title(&v, "Browse ROMs") != 0) return 4;
    step(WB_A); step(WB_A);
    v = (struct view){0};
    games_view(&v);
    if (find_title(&v, "Alpine Run") < 0) return 5;
    step(WB_RIGHT); step(WB_LEFT);
    step(WB_START);
    if (!games_keyboard()) return 6;
    step(WB_A); step(WB_START); /* filter names containing A */
    step(WB_A);
    step(WB_DOWN); step(WB_A); /* picker */
    v = (struct view){0};
    games_view(&v);
    if (find_title(&v, "gpSP") < 0 || find_title(&v, "gpSP / PicoArch") < 0) return 7;
    step(WB_DOWN); step(WB_A); /* select native */
    step(WB_DOWN); step(WB_DOWN); step(WB_A); /* favorite */
    if (!shelf_count(true)) return 8;
    step(WB_DOWN); step(WB_A);
    if (strcmp(shelf_default("gba"), "gpsp")) return 9;
    step(WB_DOWN); step(WB_A);
    if (!wb_play_pending()) return 10;
    wb_play_selected();
    if (launches != 1 || !shelf_count(false) || strcmp(shelf_get(false, 0)->emulator, "gpsp")) return 11;
    step(WB_A); step(WB_B); /* Back to systems */
    step(WB_DOWN); step(WB_DOWN); step(WB_DOWN); step(WB_A); /* NDS */
    step(WB_A); step(WB_A);
    if (wb_play_pending() || launches != 1) return 12;
    v = (struct view){0};
    games_view(&v);
    if (!v.cards[0].unavailable) return 13;
    int instruments = check_instruments();
    wb_shutdown();
    return instruments;
}
