#include "games.h"
#include "lvgl.h"
#include "shelf.h"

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
    step(WB_A); step(WB_A); /* CAN setup and simulated capture */
    step(WB_B); step(WB_UP); step(WB_UP); step(WB_A);
    char logs[2][WB_COLS];
    if (wb_logs(logs, 2) != 1) return 3;
    step(WB_DOWN); step(WB_A); step(WB_B);
    wb_tap(210, 1030); /* Games */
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
    wb_shutdown();
    return 0;
}
