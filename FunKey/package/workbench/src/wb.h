#ifndef FUNKEY_WORKBENCH_H
#define FUNKEY_WORKBENCH_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "chart.h"

enum key { WB_UP, WB_DOWN, WB_LEFT, WB_RIGHT, WB_A, WB_B, WB_START };
enum page {
    PAGE_HOME, PAGE_CAN, PAGE_SERIAL, PAGE_I2C, PAGE_GPIO,
    PAGE_LOGS, PAGE_TOOLS, PAGE_GAMES, PAGE_SETTINGS,
    PAGE_DISPLAY, PAGE_SYSTEM, PAGE_COLORS, PAGE_BUTTONS, PAGE_LOG_VIEW, PAGE_CONNECTIONS, PAGE_UTILITIES, PAGE_UTILITY,
    PAGE_GESTURES, PAGE_SOUNDS, PAGE_QUICK, PAGE_BATTERY, PAGE_CONTROLLER,
    PAGE_POWER, PAGE_SLEEP, PAGE_APPEARANCE,
    PAGE_RECORDER, PAGE_DASHBOARD, PAGE_MODBUS, PAGE_USB_EXPLORER, PAGE_PLOTTER
};

enum home_tile { HOME_GAMES, HOME_UTILITIES, HOME_TOOLS, HOME_SETTINGS, HOME_RECENT, HOME_COUNT };
#define WB_ROWS 10
#define WB_COLS 64
#define WB_SERIAL_BYTES 8192
#define WB_BYTES_PER_ROW 12
#define GAME_ROWS 7
enum game_icon {
    GI_PAD, GI_STAR, GI_CLOCK, GI_CPU, GI_ROM, GI_PLAY,
    GI_CHECK, GI_REFRESH, GI_SEARCH, GI_LAYER, GI_WARN, GI_BACK,
    GI_WIFI, GI_BLUETOOTH, GI_BATTERY, GI_USB, GI_POWER
};
enum power_choice { SCREEN_SLEEP, RESTART, POWER_OFF, POWER_ACTIONS, AUTO_SLEEP = POWER_ACTIONS, CONFIRM_ROW };
enum dialog { DIALOG_NONE, DIALOG_RESTART, DIALOG_OFF, DIALOG_EXIT,
              DIALOG_OVERWRITE, DIALOG_LOAD, DIALOG_RESET_GAME };
/* The first five quick actions are shared with the system menu. */
enum { PICO_SAVE = 5, PICO_LOAD, PICO_RESTART, PICO_EXIT, PICO_SLOT, PICO_SLOTS = 9 };
struct game_card {
    enum game_icon icon;
    char detail[96], tag[18];
    bool unavailable;
};
struct view {
    char title[40], subtitle[80], lines[WB_ROWS][WB_COLS], hint[96];
    int selected;
    int volume, controller_battery;
    int brightness, gesture_page;
    enum dialog dialog;
    bool in_game, legacy_menu, loading;
    bool pico_menu;
    int pico_slot, pico_mask;
    bool music, playing;
    int track;
    bool low_battery;
    struct chart_data chart;
    uint64_t highlight[WB_ROWS]; /* One bit per fixed-width ASCII column. */
    const uint16_t *image;
    int width, height;
    struct game_card cards[GAME_ROWS];
    char indicator[28];
    bool keyboard, number_pad;
    char keycaps[40][6];
};

void wb_init(void);
void wb_enable_touch(void);
void wb_tap(int x, int y);
void wb_key(enum key key);
void wb_tick(void);
void wb_home(void);
void wb_system_menu(void);
void wb_shortcut(char command);
void wb_game_menu(bool legacy, bool can_return);
/* -1 disables states. Otherwise bits 0..8 indicate occupied manual slots. */
void wb_pico_menu(bool can_return, int occupied_mask);
/* 0 resumes, 10+n saves, 20+n loads and 30 restarts the game. */
int wb_pico_action(void);
bool wb_native_requested(void);
bool wb_return_requested(void);
bool wb_done(void);
bool wb_sleeping(void);
/* NULL on acceptance, otherwise a short user-visible error. */
const char *wb_request_power(bool restart);
void wb_shutdown(void);
bool wb_resume_requested(void);
bool wb_play_pending(void);
void wb_play_selected(void);
int wb_save_log(const char *prefix, const char *data, size_t len);
int wb_settings_read(const char *name, void *buf, size_t size);
int wb_settings_write(const char *name, const void *data, size_t size);
int wb_logs(char lines[][WB_COLS], int cap);
int wb_read_log(const char *name, char lines[][WB_COLS], int cap);
int wb_volume(void);
int board_battery(void);
int controller_battery(void);
int wb_inspect(enum page page, char lines[][WB_COLS], int cap);

void debug_enter(enum page page);
uint32_t wb_millis(void);
void debug_leave(void);
void debug_key(enum key key);
void debug_tap_row(int row);
bool debug_capturing(void);
bool debug_tick(void);
void debug_view(struct view *v);

#endif
