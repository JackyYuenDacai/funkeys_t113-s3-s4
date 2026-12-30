/* Workbench controller. Keep page transitions separate from painting and I/O. */
#include "wb.h"
#include "render.h"
#include "motion.h"
#include "games.h"
#include "connections.h"
#include "battery.h"
#include "controller.h"
#include "utilities.h"
#include "preferences.h"
#include "appearance.h"
#include "toolbox.h"
#include "recorder.h"
#include "instruments.h"
#include "modbus.h"
#include "usb_explorer.h"
#include <time.h>
#include "lvgl.h"

#include <stdio.h>
#ifndef WB_PC
#include <errno.h>
#include <unistd.h>
#include <sys/wait.h>
#endif
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define SET(dest, ...) snprintf((dest), sizeof(dest), __VA_ARGS__)

static const enum page home[HOME_COUNT] = {
    [HOME_GAMES]=PAGE_GAMES, [HOME_UTILITIES]=PAGE_UTILITIES,
    [HOME_TOOLS]=PAGE_TOOLS, [HOME_SETTINGS]=PAGE_SETTINGS, [HOME_RECENT]=PAGE_GAMES
};
static const char *const titles[] = {
    [PAGE_HOME] = "Startup", [PAGE_CAN] = "CAN Debug", [PAGE_SERIAL] = "Serial Debug",
    [PAGE_I2C] = "I2C Tools", [PAGE_GPIO] = "GPIO", [PAGE_LOGS] = "Logs",
    [PAGE_TOOLS] = "Toolbox", [PAGE_GAMES] = "Games", [PAGE_SETTINGS] = "Settings",
    [PAGE_DISPLAY] = "Boot display", [PAGE_SYSTEM] = "System info",
    [PAGE_COLORS] = "Color bars", [PAGE_BUTTONS] = "Button test", [PAGE_LOG_VIEW] = "Log preview",
    [PAGE_CONNECTIONS] = "Connections", [PAGE_UTILITIES] = "Utilities",
    [PAGE_UTILITY] = "Utility", [PAGE_GESTURES] = "System gestures",
    [PAGE_SOUNDS] = "Sound effects", [PAGE_QUICK] = "System Menu",
    [PAGE_BATTERY] = "Battery", [PAGE_CONTROLLER] = "Controllers",
    [PAGE_POWER] = "Power", [PAGE_SLEEP] = "", [PAGE_APPEARANCE] = "Appearance"
};
static void dashboard_enter(void) { instruments_enter(false); }
static void plotter_enter(void) { instruments_enter(true); }

/* The active tool owns the ports until it is closed, including while
 * the System Menu is visible. Release it before opening another page. */
struct tool_ops {
    void (*enter)(void);
    void (*leave)(void);
    bool (*key)(enum key);
    bool (*tap)(int);
    bool (*tick)(uint32_t);
    bool (*busy)(void);
    void (*view)(struct view *);
};
static const struct tool_ops instruments[] = {
    [PAGE_RECORDER] = {recorder_enter, recorder_leave, recorder_key, recorder_tap,
                       recorder_tick, recorder_busy, recorder_view},
    [PAGE_DASHBOARD] = {dashboard_enter, instruments_leave, instruments_key, instruments_tap,
                        instruments_tick, instruments_busy, instruments_view},
    [PAGE_PLOTTER] = {plotter_enter, instruments_leave, instruments_key, instruments_tap,
                      instruments_tick, instruments_busy, instruments_view},
    [PAGE_MODBUS] = {modbus_enter, modbus_leave, modbus_key, modbus_tap,
                     modbus_tick, modbus_busy, modbus_view},
    [PAGE_USB_EXPLORER] = {usb_explorer_enter, usb_explorer_leave, usb_explorer_key,
                           usb_explorer_tap, usb_explorer_tick, usb_explorer_busy, usb_explorer_view}
};
static const char *const buttons[] = {"Up", "Down", "Left", "Right", "A", "B", "Start"};
static bool has_touch;
static struct {
    enum page page;
    const struct tool_ops *instrument;
    enum page battery_origin;
    bool power_settings, powering_down;
    int confirm_power;
    bool done, from_tools, resume, dirty;
    int utility, volume;
    bool quick, overlay, legacy, native;
    bool can_return, return_home, pico;
    enum dialog quick_dialog;
    int pico_mask, pico_slot, pico_action, quick_origin;
    int quick_row, picture;
    char quick_message[WB_COLS], recent[WB_COLS];
    bool utility_storage, browser, idle_blank;
    uint8_t timeout;
    uint32_t last_input;
    int tile, tool, row, count, log_pos, battery, controller_battery;
    uint32_t last_draw, last_power;
    char message[WB_COLS], filename[WB_COLS];
    char rows[(WB_SERIAL_BYTES + WB_BYTES_PER_ROW - 1) / WB_BYTES_PER_ROW][WB_COLS];
} state;

enum { BATTERY_ROW = 7, CONTROLLER_ROW = 8, POWER_ROW = 9, STYLE_ROW = 4, SSH_ROW = 3, SETTINGS_ROWS = WB_ROWS, QUICK_ROWS = 8 };
static const unsigned idle_seconds[] = {0, 30, 60, 120, 300, 600, 1800};
static const char *const idle_labels[] = {"Off", "30 sec", "1 min", "2 min", "5 min", "10 min", "30 min"};
static const char *const power_names[] = {"Screen sleep", "Restart", "Power off"};

uint32_t wb_millis(void) { return lv_tick_get(); }

static void update_battery(void)
{
    state.last_power = lv_tick_get();
    int controller = controller_battery();
    if (battery_tick() || state.battery != battery_level() || controller != state.controller_battery)
        state.dirty = true;
    state.controller_battery = controller;
    state.battery = battery_level();
}

static void cue(int tone)
{
    if (state.page == PAGE_UTILITY && state.utility == MUSIC) return;
    if (!state.overlay && state.volume != 0) sound_play(tone, preferences.level);
}

static bool debug_page(void)
{
    return state.page == PAGE_CAN || state.page == PAGE_SERIAL;
}

static void load_rows(void)
{
    state.row = 0;
    if (state.page == PAGE_LOGS)
        state.count = wb_logs(state.rows, COUNT(state.rows));
    else if (state.page == PAGE_LOG_VIEW)
        state.count = wb_read_log(state.filename, state.rows, COUNT(state.rows));
    else
        state.count = wb_inspect(state.page, state.rows, COUNT(state.rows));
    if (state.count < 0) {
        SET(state.message, "%.60s", strerror(-state.count));
        state.count = 0;
    }
}

static void enter(enum page page)
{
    if (page == PAGE_POWER) {
        if (state.page != PAGE_SLEEP) state.power_settings = state.page == PAGE_SETTINGS;
        state.confirm_power = 0;
    }
    if (page == PAGE_BATTERY) state.battery_origin = state.page;
    if (state.page == PAGE_CONTROLLER) controller_leave();
    if (state.page == PAGE_APPEARANCE) appearance_leave();
    if (debug_page())
        debug_leave();
    if (state.page == PAGE_GAMES)
        games_leave();
    if (state.page == PAGE_CONNECTIONS)
        connections_leave();
    if (state.page == PAGE_UTILITY) utility_close();
    if (state.instrument) state.instrument->leave();
    state.page = page;
    state.instrument = (unsigned)page < COUNT(instruments) && instruments[page].enter
        ? &instruments[page] : NULL;
    state.message[0] = 0;
    state.row = state.count = 0;
    if (state.instrument) {
        state.instrument->enter();
        return;
    }
    switch (page) {
    case PAGE_HOME:
        games_last_title(state.recent, sizeof state.recent);
        break;
    case PAGE_APPEARANCE:
        appearance_open();
        state.row = appearance_theme();
        break;
    case PAGE_BATTERY:
        update_battery();
        break;
    case PAGE_CONTROLLER:
        controller_enter();
        break;
    case PAGE_UTILITY:
        utility_open((enum utility)state.utility);
        break;
    case PAGE_CAN: case PAGE_SERIAL:
        debug_enter(page);
        break;
    case PAGE_GAMES:
        games_enter();
        if (state.tile == HOME_RECENT) games_open_recent();
        break;
    case PAGE_LOGS: case PAGE_LOG_VIEW: case PAGE_I2C:
    case PAGE_GPIO: case PAGE_DISPLAY: case PAGE_SYSTEM:
        load_rows();
        break;
    case PAGE_TOOLS:
        state.from_tools = false;
        break;
    case PAGE_BUTTONS:
        SET(state.message, "Press a button");
        break;
    default:
        break;
    }
}

void wb_home(void)
{
    enter(state.from_tools ? PAGE_TOOLS : PAGE_HOME);
}

static void make_view(struct view *v)
{
    v->volume = state.volume;
    v->selected = -1;
    SET(v->hint, "D-pad Move       A Select       B Back");
    if (state.instrument) {
        SET(v->title, "%s", toolbox[state.tool].label);
        state.instrument->view(v);
        return;
    }
    SET(v->title, "%s", titles[state.page]);
    if (debug_page()) {
        debug_view(v);
        return;
    }
    switch (state.page) {
    case PAGE_APPEARANCE:
        v->selected = state.row;
        appearance_view(v);
        break;
    case PAGE_SLEEP: break;
    case PAGE_POWER:
        if (state.confirm_power)
            v->dialog = state.confirm_power == RESTART ? DIALOG_RESTART : DIALOG_OFF;
        if (state.powering_down) {
            SET(v->title, "%s", state.confirm_power == RESTART ? "Restarting..." : "Powering off...");
            SET(v->subtitle, "Please wait");
            v->hint[0] = 0;
        } else if (state.confirm_power) {
            SET(v->title, "%s T113Boy?", power_names[state.confirm_power]);
            SET(v->subtitle, "Unsaved changes may be lost.");
            SET(v->lines[0], "Cancel");
            SET(v->lines[CONFIRM_ROW], "%s", power_names[state.confirm_power]);
            v->selected = state.row;
        } else {
            SET(v->subtitle, "Choose a power action");
            for (int i = 0; i < POWER_ACTIONS; ++i)
                SET(v->lines[i], "%s", power_names[i]);
            SET(v->lines[AUTO_SLEEP], "%s", idle_labels[state.timeout]);
            SET(v->lines[5], "%.44s", state.message);
            v->selected = state.row;
        }
        break;
    case PAGE_BATTERY: battery_view(v); break;
    case PAGE_CONTROLLER: controller_view(v); break;
    case PAGE_UTILITY:
        utility_view(v);
        break;
    case PAGE_UTILITIES:
        for (int i = 0; i < UTILITY_COUNT; ++i) SET(v->lines[i], "%s", utility_names[i]);
        if (*state.message) SET(v->lines[WEB_BROWSER], "%s", state.message);
        v->selected = state.utility;
        break;
    case PAGE_HOME:
        for (int i = 0; i < COUNT(home); i++)
            SET(v->lines[i], "%s", titles[home[i]]);
        SET(v->lines[HOME_RECENT], "Recently played");
        SET(v->subtitle, "%s", state.recent);
        v->selected = state.tile;
        break;
    case PAGE_TOOLS: {
        SET(v->subtitle, "Interfaces, instruments and diagnostics");
        v->selected = state.tool;
        break;
    }
    case PAGE_GESTURES: case PAGE_SOUNDS:
        preference_view(v, state.page, state.row);
        if (*state.message) SET(v->lines[9], "%.44s", state.message);
        break;
    case PAGE_SETTINGS:
        SET(v->subtitle, "Connections and controls");
        SET(v->lines[0], "Wi-Fi");
        SET(v->lines[1], "Bluetooth");
        SET(v->lines[2], "USB & FTP");
        SET(v->lines[SSH_ROW], "SSH remote");
        SET(v->lines[STYLE_ROW], "Appearance");
        SET(v->lines[5], "Gestures");
        SET(v->lines[6], "Sound effects");
        SET(v->lines[BATTERY_ROW], "Battery");
        SET(v->lines[CONTROLLER_ROW], "Controllers");
        SET(v->lines[POWER_ROW], "Power");
        v->selected = state.row;
        break;
    case PAGE_BUTTONS:
        SET(v->subtitle, "Controller input");
        SET(v->lines[3], "Last key     %.30s", state.message);
        SET(v->hint, "Press B to return");
        break;
    case PAGE_CONNECTIONS:
        connections_view(v);
        break;
    case PAGE_GAMES:
        games_view(v);
        break;
    case PAGE_COLORS:
        break;
    default: {
        bool list = state.page == PAGE_LOGS;
        int first = list ? (state.row / WB_ROWS) * WB_ROWS : state.row;
        if (state.page == PAGE_LOG_VIEW)
            SET(v->subtitle, "%s", state.filename);
        else if (list)
            SET(v->subtitle, "Saved captures   %d", state.count);
        else
            SET(v->subtitle, "Read only    %d / %d", state.count ? first + 1 : 0, state.count);
        if (list && state.count)
            v->selected = state.row - first;
        for (int i = 0; i < WB_ROWS && i + first < state.count; i++)
            SET(v->lines[i], "%s", state.rows[first + i]);
        if (!state.count)
            SET(v->lines[1], "%.44s", state.message[0] ? state.message :
                (list ? "No saved captures yet" : "No data"));
        SET(v->hint, "D-pad Scroll    A %s    B Back", list && state.count ? "Open" : "Refresh");
        break;
    }
    }
}

static bool pico_occupied(void)
{
    return state.pico_mask >= 0 && (state.pico_mask & (1 << state.pico_slot));
}

static void quick_confirmation(struct view *v)
{
    v->dialog = state.quick_dialog;
    v->volume = state.volume;
    v->selected = state.quick_row;
    SET(v->lines[0], "Cancel");
    SET(v->hint, "D-pad Move       A Select       B Cancel");
    SET(v->subtitle, "Unsaved progress may be lost.");
    if (v->dialog == DIALOG_OVERWRITE) {
        SET(v->title, "Overwrite slot %d?", state.pico_slot + 1);
        SET(v->subtitle, "This will replace the previous save in this slot.");
        SET(v->lines[1], "Overwrite");
    } else if (v->dialog == DIALOG_LOAD) {
        SET(v->title, "Load slot %d?", state.pico_slot + 1);
        SET(v->lines[1], "Load state");
    } else if (v->dialog == DIALOG_RESET_GAME) {
        SET(v->title, "Restart game?");
        SET(v->lines[1], "Restart game");
    } else {
        SET(v->title, "%s", state.can_return ? "Return to startup?" : "Exit game?");
        SET(v->lines[1], "%s", state.can_return ? "Exit game and return" : "Exit game");
    }
}

static void refresh(void)
{
    struct view v = {0};
    if (state.quick_dialog) {
        quick_confirmation(&v);
    } else if (state.quick) {
        v.in_game = state.overlay;
        v.legacy_menu = state.legacy;
        v.brightness = state.picture;
        v.volume = state.volume;
        v.selected = state.quick_row;
        SET(v.title, "%s", titles[PAGE_QUICK]);
        SET(v.subtitle, "%s", state.overlay ? "Paused  /  B or repeat gesture to resume" : "Quick controls");
        if (state.page == PAGE_RECORDER && recorder_busy())
            SET(v.subtitle, "Recording  /  Leaving the tool stops recording");
        if (state.page == PAGE_MODBUS && modbus_busy())
            SET(v.subtitle, "Modbus polling active  /  Leave tool to stop");
        SET(v.lines[0], "Resume");
        if (state.pico) {
            v.pico_menu = true;
            v.pico_slot = state.pico_slot;
            v.pico_mask = state.pico_mask;
            SET(v.title, "Game paused");
            if (state.pico_mask >= 0) {
                SET(v.subtitle, "Slot %d    /    %s", state.pico_slot + 1,
                    pico_occupied() ? "Saved" : "Empty");
                SET(v.lines[PICO_SAVE], "Save state");
                SET(v.lines[PICO_LOAD], "Load state");
            } else SET(v.subtitle, "Save states unavailable for this game");
            SET(v.lines[PICO_RESTART], "Restart game");
            SET(v.lines[PICO_EXIT], "%s", state.can_return ? "Return to startup" : "Exit game");
        } else if (state.overlay) {
            if (state.legacy) SET(v.lines[5], "Emulator menu");
            if (state.can_return) SET(v.lines[5 + state.legacy], "Return to startup");
        } else {
            SET(v.lines[5], "Settings");
            SET(v.lines[6], "Home");
            SET(v.lines[7], "Power");
        }
        SET(v.lines[9], "%s", state.quick_message);
        if (state.pico && *state.quick_message) SET(v.subtitle, "%s", state.quick_message);
        SET(v.hint, "D-pad Move       A Select       B Resume");
        if (state.pico && state.quick_row >= PICO_SLOT)
            SET(v.hint, "Left / right  Slot      A  %s      B  Resume", pico_occupied() ? "Select load" : "Select save");
    } else if (state.browser) {
        v.loading = true;
        SET(v.lines[0], "Web browser");
        SET(v.subtitle, "NetSurf");
        SET(v.hint, "Opening app");
    } else make_view(&v);
    v.controller_battery = state.controller_battery;
    v.low_battery = battery_low();
    if (v.low_battery && state.quick && !state.quick_dialog)
        SET(v.subtitle, "%s battery (%d%%)   Save now and connect power",
            state.battery <= 8 ? "Critical" : "Low", state.battery);
    render_view(state.quick ? PAGE_QUICK : state.page, &v, state.battery);
    state.dirty = false;
    state.last_draw = lv_tick_get();
}

bool wb_sleeping(void) { return state.idle_blank || state.page == PAGE_SLEEP; }

static void wake_screen(void)
{
    motion_input();
    connections_sleep(false);
    if (!state.idle_blank) enter(PAGE_POWER);
    state.idle_blank = false;
    update_battery();
    refresh();
}

void wb_system_menu(void)
{
    if (state.done || wb_play_pending() || state.powering_down) return;
    state.last_input = lv_tick_get();
    if (wb_sleeping()) { wake_screen(); return; }
    motion_input();
    if (state.confirm_power) {
        state.row = state.confirm_power;
        state.confirm_power = 0;
        refresh();
        return;
    }
    if (state.overlay && state.quick) { state.done = true; return; }
    state.quick = !state.quick;
    state.quick_row = 0;
    state.quick_message[0] = 0;
    state.picture = picture_level();
    cue(state.quick ? preferences.open : preferences.move);
    refresh();
}

void wb_game_menu(bool legacy, bool can_return)
{
    state.overlay = true;
    state.legacy = legacy;
    state.can_return = can_return;
    wb_system_menu();
}

bool wb_native_requested(void) { return state.native; }
bool wb_return_requested(void) { return state.return_home; }

void wb_pico_menu(bool can_return, int occupied_mask)
{
    state.pico = true;
    state.pico_mask = occupied_mask;
    wb_game_menu(false, can_return);
}

int wb_pico_action(void) { return state.pico_action; }

static int quick_rows(void)
{
    if (state.quick_dialog) return 2;
    if (state.pico) return state.pico_mask < 0 ? PICO_SLOT : PICO_SLOT + PICO_SLOTS;
    return state.overlay ? 5 + state.legacy + state.can_return : QUICK_ROWS;
}

static void quick_confirm(enum dialog dialog, int origin)
{
    state.quick_dialog = dialog;
    state.quick_origin = origin;
    state.quick_row = 0;
}

/* Vertical movement follows the visible rows. Keep the same column when
 * moving between paired buttons, and skip unavailable state actions. */
static void pico_move(enum key key)
{
    int row = state.quick_row;
    bool states = state.pico_mask >= 0;
    bool right = row && row < PICO_SLOT && !(row & 1);
    if (key == WB_LEFT || key == WB_RIGHT) {
        if (row >= PICO_SLOT) {
            int d = key == WB_LEFT ? -1 : 1;
            state.pico_slot = (state.pico_slot + d + PICO_SLOTS) % PICO_SLOTS;
            row = PICO_SLOT + state.pico_slot;
        } else if (row) row += right ? -1 : 1;
    } else if (key == WB_DOWN) {
        if (!row) row = states ? PICO_SAVE : 1;
        else if (row >= PICO_SLOT) row = 1;
        else if (row <= 2) row += 2;
        else if (row <= 4) row = PICO_RESTART + right;
        else if (row <= PICO_LOAD) row = PICO_SLOT + state.pico_slot;
        else row = 0;
    } else {
        if (!row) row = PICO_EXIT;
        else if (row >= PICO_SLOT) row = pico_occupied() ? PICO_LOAD : PICO_SAVE;
        else if (row <= 2) row = states ? PICO_SLOT + state.pico_slot : 0;
        else if (row <= 4) row -= 2;
        else if (row <= PICO_LOAD) row = 0;
        else row = 3 + right;
    }
    state.quick_row = row == PICO_LOAD && !pico_occupied() ? PICO_SAVE : row;
}

static void pico_select(void)
{
    int row = state.quick_row;
    if (row == PICO_EXIT) quick_confirm(DIALOG_EXIT, row);
    else if (row == PICO_RESTART) quick_confirm(DIALOG_RESET_GAME, row);
    else if (state.pico_mask < 0) return;
    else if (row >= PICO_SLOT) {
        state.pico_slot = row - PICO_SLOT;
        state.quick_row = pico_occupied() ? PICO_LOAD : PICO_SAVE;
    } else if (row == PICO_LOAD) {
        if (pico_occupied()) quick_confirm(DIALOG_LOAD, row);
    } else if (row == PICO_SAVE) {
        if (pico_occupied()) quick_confirm(DIALOG_OVERWRITE, row);
        else {
            state.pico_action = 10 + state.pico_slot;
            state.done = true;
        }
    }
}

static void quick_key(enum key key)
{
    if (state.pico) state.quick_message[0] = 0;
    if (state.quick_dialog && (key == WB_B || key == WB_A)) {
        if (key == WB_A && state.quick_row == 1) {
            if (state.quick_dialog == DIALOG_EXIT) state.return_home = true;
            else if (state.quick_dialog == DIALOG_OVERWRITE) state.pico_action = 10 + state.pico_slot;
            else if (state.quick_dialog == DIALOG_LOAD) state.pico_action = 20 + state.pico_slot;
            else if (state.quick_dialog == DIALOG_RESET_GAME) state.pico_action = 30;
            state.done = true;
        } else {
            state.quick_dialog = DIALOG_NONE;
            state.quick_row = state.quick_origin;
        }
    } else if (key == WB_B || (key == WB_A && !state.quick_row)) {
        if (state.overlay) state.done = true;
        else state.quick = false;
    }
    else if (key == WB_UP || key == WB_DOWN || key == WB_LEFT || key == WB_RIGHT) {
        if (state.pico && !state.quick_dialog) { pico_move(key); return; }
        int row = state.quick_row, n = quick_rows();
        int d = key == WB_UP || key == WB_LEFT ? -1 : 1;
        if (key == WB_LEFT || key == WB_RIGHT || state.quick_dialog)
            state.quick_row = (row + d + n) % n;
        else if (!row) state.quick_row = d < 0 ? n-1 : 1;
        else if (row <= 4) {
            int next = row + d*2;
            if (next < 1) state.quick_row = 0;
            else if (next < 5) state.quick_row = next;
            else state.quick_row = n == 5 ? 0 : row == 3 ? 5 : n-1;
        } else state.quick_row = d > 0 ? 0 : row == 5 ? 3 : 4;
    } else if (key == WB_A && state.quick_row <= 4) {
        static const enum action actions[] = {DISABLED, QUIETER, LOUDER, DIMMER, BRIGHTER};
        int value = adjust_control(actions[state.quick_row]);
        state.quick_message[0] = 0;
        if (value < 0) SET(state.quick_message, "Control unavailable");
        else if (state.quick_row <= 2) state.volume = value;
        else state.picture = value;
    } else if (key == WB_A && state.pico) {
        pico_select();
    } else if (key == WB_A && state.overlay) {
        if (state.can_return && state.quick_row == quick_rows() - 1)
            quick_confirm(DIALOG_EXIT, state.quick_row);
        else state.native = state.done = true;
    } else if (key == WB_A) {
        state.quick = state.from_tools = state.utility_storage = false;
        if (state.quick_row == 5) state.tile = HOME_SETTINGS;
        enter(state.quick_row == 5 ? PAGE_SETTINGS : state.quick_row == 7 ? PAGE_POWER : PAGE_HOME);
        if (state.quick_row == 7) state.power_settings = false;
    }
}

void wb_shortcut(char command)
{
    if (command == 'M') { wb_system_menu(); return; }
    if (state.done || state.powering_down || wb_play_pending()) return;
    state.last_input = lv_tick_get();
    if (wb_sleeping()) { wake_screen(); return; }
    if (command == 'I') return;
    motion_input();
    if (state.overlay) {
        if (command == 'H' && (state.can_return || state.pico)) {
            quick_confirm(DIALOG_EXIT, state.pico ? PICO_EXIT : 4 + state.legacy + state.can_return);
            refresh();
        }
        return;
    }
    if (state.page == PAGE_CONNECTIONS || state.confirm_power) return;
    if (command != 'H' && command != 'S' && command != 'P') return;
    state.quick = state.from_tools = state.utility_storage = false;
    state.tile = command == 'S' ? HOME_SETTINGS : HOME_GAMES;
    enter(command == 'H' ? PAGE_HOME : command == 'S' ? PAGE_SETTINGS : PAGE_POWER);
    refresh();
}

void wb_init(void)
{
    memset(&state, 0, sizeof(state));
    state.last_input = lv_tick_get();
#ifndef WB_PC
    if (wb_settings_read("idle-sleep-v1", &state.timeout, sizeof state.timeout) ||
        state.timeout >= COUNT(idle_seconds)) state.timeout = 0;
#endif
    appearance_init();
    games_last_title(state.recent, sizeof state.recent);
    controller_init();
    battery_init();
    state.controller_battery = controller_battery();
    state.battery = battery_level();
    state.last_power = lv_tick_get();
#ifdef WB_PC
    state.volume = 50;
#else
    state.volume = wb_volume();
#endif
    preferences_load();
    render_init(has_touch);
    refresh();
}

bool wb_done(void) { return state.done; }

bool wb_resume_requested(void) { return state.resume; }

bool wb_play_pending(void)
{
    return state.browser || (state.page == PAGE_GAMES && games_pending());
}

static bool run_browser(void)
{
#ifndef WB_PC
    pid_t child = fork();
    if (child < 0) return false;
    if (!child) {
        execl("/usr/bin/t113-browser", "t113-browser", (char *)NULL);
        _exit(127);
    }
    int status;
    while (waitpid(child, &status, 0) < 0)
        if (errno != EINTR) return false;
    return WIFEXITED(status) && !WEXITSTATUS(status);
#else
    return true;
#endif
}

void wb_play_selected(void)
{
    if (!wb_play_pending()) return;
    time_t before = time(NULL);
    sound_stop();
    if (state.browser) {
        state.browser = false;
        state.message[0] = 0;
        if (!run_browser()) SET(state.message, "Browser failed");
    } else {
        if (games_run()) {
            state.from_tools = false;
            enter(PAGE_HOME);
        }
        time_t after = time(NULL);
        if (after > before && after - before < 7 * 86400) utility_played(after - before);
    }
    state.last_input = lv_tick_get();
    motion_input();
    update_battery();
    preferences_load();
    refresh();
    lv_obj_invalidate(lv_scr_act());
}

static void game_action(enum game_action action)
{
    if (action == GAME_HOME) wb_home();
    if (action == GAME_RESUME) state.resume = state.done = true;
}

void wb_shutdown(void)
{
    sound_stop();
    if (state.instrument) {
        state.instrument->leave();
        state.instrument = NULL;
    }
    if (state.page == PAGE_APPEARANCE) appearance_leave();
    render_free();
    appearance_free();
    if (state.page == PAGE_CONTROLLER) controller_leave();
    if (state.page == PAGE_UTILITY) utility_close();
    if (state.page == PAGE_CONNECTIONS) connections_leave();
    connections_restore();
    if (state.page == PAGE_GAMES)
        games_leave();
    if (debug_page())
        debug_leave();
}

static void list_key(enum key key)
{
    bool list = state.page == PAGE_LOGS;
    int limit = state.count - (list ? 1 : WB_ROWS);
    if (key == WB_A) {
        if (list && state.count) {
            state.log_pos = state.row;
            SET(state.filename, "%s", state.rows[state.row]);
            enter(PAGE_LOG_VIEW);
        } else {
            enter(state.page);
        }
        return;
    }
    if (key == WB_UP) state.row--;
    if (key == WB_DOWN) state.row++;
    if (key == WB_LEFT) state.row -= WB_ROWS;
    if (key == WB_RIGHT) state.row += WB_ROWS;
    if (state.row > limit) state.row = limit;
    if (state.row < 0) state.row = 0;
}

static void power_key(enum key key)
{
    bool prev = key == WB_UP || key == WB_LEFT;
    if (prev || key == WB_DOWN || key == WB_RIGHT) {
        if (state.confirm_power) state.row = state.row ? 0 : CONFIRM_ROW;
        else state.row = (state.row + (prev ? AUTO_SLEEP : 1)) % (AUTO_SLEEP+1);
        state.message[0] = 0;
        return;
    }
    if (key != WB_A && key != WB_B) return;
    if (state.confirm_power) {
        if (key == WB_A && state.row == CONFIRM_ROW) {
            state.powering_down = true;
            refresh();
            lv_refr_now(NULL);
            sound_stop();
            const char *error = wb_request_power(state.confirm_power == RESTART);
            if (!error) return;
            state.powering_down = false;
            SET(state.message, "%.44s", error);
        }
        state.row = state.confirm_power;
        state.confirm_power = 0;
    } else if (key == WB_B) {
        enter(state.power_settings ? PAGE_SETTINGS : PAGE_HOME);
        if (state.power_settings) state.row = POWER_ROW;
    } else if (state.row == AUTO_SLEEP) {
        uint8_t next = (state.timeout + 1) % COUNT(idle_seconds);
#ifndef WB_PC
        if (wb_settings_write("idle-sleep-v1", &next, sizeof next)) {
            SET(state.message, "Cannot save. Check SD storage.");
            return;
        }
#endif
        state.timeout = next;
        state.message[0] = 0;
    } else if (state.row == SCREEN_SLEEP) {
        sound_stop();
        enter(PAGE_SLEEP);
        connections_sleep(true);
    } else {
        state.confirm_power = state.row;
        state.row = 0;
    }
}

void wb_key(enum key key)
{
    if (state.done || state.powering_down || wb_play_pending() || (unsigned)key >= (unsigned)COUNT(buttons))
        return;
    state.last_input = lv_tick_get();
    if (wb_sleeping()) { wake_screen(); return; }
    motion_input();
    bool changing = !state.quick && (state.page == PAGE_GESTURES || state.page == PAGE_SOUNDS)
                    && (key == WB_LEFT || key == WB_RIGHT || key == WB_A);
    if (!changing && !(state.quick && key == WB_A && state.quick_row <= 4))
        cue(key == WB_A || key == WB_START ? preferences.open : preferences.move);
    if (state.quick) {
        quick_key(key);
        if (key == WB_A && state.quick_row <= 4) cue(preferences.move);
    } else if (state.page == PAGE_APPEARANCE) {
        if (key == WB_B) {
            enter(PAGE_SETTINGS);
            state.row = STYLE_ROW;
        } else if (key == WB_A) appearance_change(state.row, 0);
        else if (key == WB_LEFT || key == WB_RIGHT) {
            int d = key == WB_LEFT ? -1 : 1;
            if (state.row == WALLPAPER_ROW || state.row == MOTION_ROW) appearance_change(state.row,d);
            else if (state.row == EXPORT_ROW) state.row = d>0 ? RELOAD_ROW : MOTION_ROW;
            else if (state.row == RELOAD_ROW) state.row = d>0 ? MOTION_ROW : EXPORT_ROW;
            else state.row = appearance_move(state.row,d);
        } else if (key == WB_UP || key == WB_DOWN) {
            int focus = appearance_theme();
            if (focus<0 || focus>=3) focus=0;
            if (state.row<3) state.row = key==WB_UP ? WALLPAPER_ROW : EXPORT_ROW;
            else if (state.row==WALLPAPER_ROW) state.row = key==WB_UP ? RELOAD_ROW : focus;
            else state.row = key==WB_UP ? focus : WALLPAPER_ROW;
        }
    } else if (state.page == PAGE_POWER) {
        power_key(key);
    } else if (state.page == PAGE_BATTERY) {
        if (key == WB_B) {
            enter(state.battery_origin);
            if (state.page == PAGE_SETTINGS) state.row = BATTERY_ROW;
        } else {
            battery_key(key);
            state.battery = battery_level();
        }
    } else if (state.page == PAGE_CONTROLLER) {
        if (controller_key(key)) {
            enter(PAGE_SETTINGS);
            state.row = CONTROLLER_ROW;
        }
    } else if (state.page == PAGE_GESTURES || state.page == PAGE_SOUNDS) {
        int count = preference_rows(state.page);
        if (key == WB_B) {
            int row = state.page == PAGE_GESTURES ? 5 : 6;
            enter(PAGE_SETTINGS);
            state.row = row;
        } else if (state.page == PAGE_GESTURES && key == WB_START) {
            state.row = (state.row + 5) % count;
            state.message[0] = 0;
        } else if (key == WB_UP || key == WB_DOWN) {
            state.row = (state.row + count + (key == WB_UP ? -1 : 1)) % count;
            state.message[0] = 0;
        } else if (changing) {
            int rc = preference_change(state.page, state.row, key == WB_LEFT ? -1 : 1);
            bool preview = state.page == PAGE_SOUNDS && state.row >= 3;
            SET(state.message, "%.44s", rc ? strerror(-rc) : preview ? "Preview" : "Saved");
            if (state.page == PAGE_SOUNDS) {
                int tone = state.row == 0 || state.row == 3 ? preferences.move : preferences.open;
                if (state.row == 2 && !tone) tone = preferences.move;
                if (!rc && (!tone || !preferences.level || !state.volume))
                    SET(state.message, "%s", preview ? "Muted" : "Saved - muted");
                cue(tone);
            } else cue(preferences.open);
        }
    } else if (state.page == PAGE_UTILITY) {
        if (utility_key(key)) enter(PAGE_UTILITIES);
    } else if (state.page == PAGE_UTILITIES) {
        if (state.utility == WEB_BROWSER) {
            if (key == WB_UP) state.utility = MUSIC;
            if (key == WB_DOWN) state.utility = 0;
        } else if (state.utility == MUSIC) {
            if (key == WB_UP) state.utility = GALLERY;
            if (key == WB_DOWN) state.utility = WEB_BROWSER;
        } else if (key == WB_LEFT || key == WB_RIGHT) {
            state.utility ^= 1;
        } else if (key == WB_UP || key == WB_DOWN) {
            int next = state.utility + (key == WB_UP ? -2 : 2);
            state.utility = next < 0 ? WEB_BROWSER : next >= MUSIC ? MUSIC : next;
        }
        if (key == WB_B) enter(PAGE_HOME);
        if (key == WB_A) {
            switch (state.utility) {
            case WEB_BROWSER: state.browser = true; break;
            case STORAGE:
                state.utility_storage = true;
                enter(PAGE_CONNECTIONS);
                connections_enter(USB_STORAGE);
                break;
            default: enter(PAGE_UTILITY); break;
            }
        }
    } else if (state.page == PAGE_CONNECTIONS) {
        bool back_to_settings = connections_key(key);
        if (back_to_settings && state.utility_storage) {
            state.utility_storage = false;
            enter(PAGE_UTILITIES);
        } else if (back_to_settings) {
            int row = state.row;
            enter(PAGE_SETTINGS);
            state.row = row;
        }
    } else if (state.page == PAGE_GAMES) {
        game_action(games_key(key));
    } else if (state.instrument) {
        if (state.instrument->key(key)) wb_home();
    } else if (debug_page()) {
        debug_key(key);
    } else if (state.page == PAGE_HOME) {
        if (key == WB_UP) state.tile = state.tile < 2 ? HOME_RECENT : state.tile - 2;
        if (key == WB_DOWN) {
            if (state.tile == HOME_RECENT) state.tile = HOME_GAMES;
            else state.tile = state.tile >= 2 ? HOME_RECENT : state.tile + 2;
        }
        if ((key == WB_LEFT || key == WB_RIGHT) && state.tile != HOME_RECENT) state.tile ^= 1;
        if (key == WB_B) state.tile = 0;
        if (key == WB_A) enter(home[state.tile]);
        if (key == WB_START) enter(PAGE_TOOLS);
    } else if (key == WB_B) {
        if (state.page == PAGE_LOG_VIEW) {
            enter(PAGE_LOGS);
            if (state.log_pos < state.count) state.row = state.log_pos;
        } else {
            wb_home();
        }
    } else if (state.page == PAGE_TOOLS) {
        int row = state.tool % TOOL_ROWS, column = state.tool / TOOL_ROWS;
        if (key == WB_LEFT || key == WB_RIGHT)
            column = (column + TOOL_COLUMNS + (key == WB_LEFT ? -1 : 1)) % TOOL_COLUMNS;
        if (key == WB_UP || key == WB_DOWN)
            row = (row + TOOL_ROWS + (key == WB_UP ? -1 : 1)) % TOOL_ROWS;
        state.tool = column * TOOL_ROWS + row;
        if (key == WB_A) {
            state.from_tools = true;
            enter(toolbox[state.tool].page);
        }
    } else if (state.page == PAGE_SETTINGS) {
        if (key == WB_A && state.row == STYLE_ROW) {
            enter(PAGE_APPEARANCE);
        } else if (key == WB_A && state.row == POWER_ROW) {
            enter(PAGE_POWER);
        } else if (key == WB_A && state.row == BATTERY_ROW) {
            enter(PAGE_BATTERY);
        } else if (key == WB_A && state.row == CONTROLLER_ROW) {
            enter(PAGE_CONTROLLER);
        } else if (key == WB_A && state.row >= 5) {
            preferences_load();
            enter(state.row == 5 ? PAGE_GESTURES : PAGE_SOUNDS);
        } else if (key == WB_A) {
            int row = state.row;
            enter(PAGE_CONNECTIONS);
            state.row = row;
            connections_enter((enum service)row);
        } else if (key == WB_LEFT || key == WB_RIGHT) {
            state.row = (state.row + SETTINGS_ROWS/2) % SETTINGS_ROWS;
        } else if (key == WB_UP || key == WB_DOWN) {
            int height = SETTINGS_ROWS/2;
            state.row = state.row/height*height + (state.row + (key == WB_UP ? height-1 : 1)) % height;
        }
    } else if (state.page == PAGE_BUTTONS) {
        SET(state.message, "%s", buttons[key]);
    } else if (state.page == PAGE_COLORS) {
        wb_home();
    } else {
        list_key(key);
    }
    if (!state.done) refresh();
}

void wb_enable_touch(void)
{
    has_touch = true;
}

void wb_tap(int x, int y)
{
    if (!has_touch || state.done || state.powering_down || wb_play_pending()) return;
    state.last_input = lv_tick_get();
    if (wb_sleeping()) { wake_screen(); return; }
    motion_input();
    if (state.quick) {
        int key = render_key_at(x, y), row = render_row_at(x, y);
        if (key >= 0) wb_key((enum key)key);
        else if (row >= 0 && row < quick_rows()) { state.quick_row = row; wb_key(WB_A); }
        return;
    }
    if (state.page == PAGE_HOME || state.page == PAGE_UTILITIES) {
        if (state.page == PAGE_HOME && x >= 262 && x < 502 && y >= 1142 && y < 1222) {
            cue(preferences.open);
            enter(PAGE_POWER);
            refresh();
            return;
        }
        if (x >= 770 && x < 1060 && y >= 15 && y < 112) {
            enter(PAGE_BATTERY);
            refresh();
            return;
        }
        if (state.page == PAGE_UTILITIES && y >= 1140 && x >= 800) { wb_key(WB_B); return; }
        int tile = render_tile_at(x, y);
        if (tile >= 0) {
            if (state.page == PAGE_HOME) state.tile = tile;
            else state.utility = tile;
            wb_key(WB_A);
        }
        return;
    }
    if (state.page == PAGE_COLORS) {
        wb_key(WB_B);
        return;
    }
    int key = render_key_at(x, y);
    if (key >= 0) {
        wb_key((enum key)key);
        return;
    }
    if (state.page == PAGE_CONNECTIONS) {
        int index = render_game_item(x, y, connections_keyboard());
        if (index < 0) return;
        cue(preferences.open);
        connections_tap(index);
        refresh();
        return;
    }
    if (state.page == PAGE_GAMES) {
        int index = render_game_item(x, y, games_keyboard());
        if (index >= 0) {
            cue(preferences.open);
            game_action(games_tap(index));
            if (!state.done) refresh();
        }
        return;
    }
    int row = render_row_at(x, y);
    if (row < 0) return;
    if (state.page == PAGE_APPEARANCE) {
        if(row==THEME_PREV || row==THEME_NEXT) {
            state.row=appearance_move(0,row==THEME_PREV ? -1 : THEME_COUNT);
            refresh();
        } else if(row==WALL_PREV || row==WALL_NEXT) {
            state.row=WALLPAPER_ROW;
            wb_key(row==WALL_PREV ? WB_LEFT : WB_RIGHT);
        } else if(row>=THEME_COUNT || appearance_option(row)) {
            state.row=row;
            wb_key(WB_A);
        }
    } else if (state.page == PAGE_POWER) {
        /* Confirmation never overlaps the row that opened it. */
        if (state.confirm_power ? (row != 0 && row != CONFIRM_ROW) : row > AUTO_SLEEP) return;
        state.row = row;
        wb_key(WB_A);
    } else if (state.page == PAGE_CONTROLLER) {
        cue(preferences.open);
        controller_tap(row);
        refresh();
    } else if (state.page == PAGE_BATTERY) {
        wb_key(WB_A);
    } else if (state.page == PAGE_UTILITY) {
        cue(preferences.open);
        utility_tap(row);
        refresh();
    } else if (state.instrument) {
        cue(preferences.open);
        if (state.instrument->tap(row)) wb_home();
        refresh();
    } else if (debug_page()) {
        cue(preferences.open);
        debug_tap_row(row);
        refresh();
    } else if (state.page == PAGE_TOOLS) {
        if (row >= TOOL_COUNT) return;
        state.tool = row;
        wb_key(WB_A);
    } else if (state.page == PAGE_LOGS) {
        int index = (state.row / WB_ROWS) * WB_ROWS + row;
        if (index >= state.count) return;
        state.row = index;
        wb_key(WB_A);
    } else if (state.page == PAGE_GESTURES) {
        if (row >= 5) {
            state.row = (state.row + (row == 5 ? 10 : 5)) % preference_rows(PAGE_GESTURES);
            state.message[0] = 0;
            refresh();
        } else {
            state.row = state.row/5*5 + row;
            wb_key(WB_A);
        }
    } else if ((state.page == PAGE_SETTINGS && row < SETTINGS_ROWS) ||
               ((state.page == PAGE_SOUNDS) &&
                row < preference_rows(state.page))) {
        state.row = row;
        wb_key(WB_A);
    }
}

void wb_tick(void)
{
    if (wb_sleeping() || state.powering_down) return;
    /* A quiet monitor may still be waiting for its first frame or a trigger.
     * Keep polling even when a monitor submenu obscures the live view. */
    if (state.overlay || state.page == PAGE_CONNECTIONS || (state.page == PAGE_UTILITY && utility_busy()) ||
        (debug_page() && debug_capturing()) || (state.instrument && state.instrument->busy()) ||
        state.confirm_power || state.done || wb_play_pending()) {
        state.last_input = lv_tick_get();
    } else if (state.timeout && lv_tick_elaps(state.last_input) >= idle_seconds[state.timeout]*1000u) {
        if (connections_in_use()) {
            state.last_input = lv_tick_get();
            return;
        }
        connections_sleep(true);
        state.idle_blank = true;
        sound_stop();
        render_view(PAGE_SLEEP, &(struct view){0}, state.battery);
        return;
    }
    render_animate(lv_tick_get());
    if (!state.overlay && state.page != PAGE_CONNECTIONS) connections_maintain(lv_tick_get());
    if (state.page == PAGE_CONTROLLER && !state.quick && controller_tick()) state.dirty = true;
    if (state.page == PAGE_CONNECTIONS && connections_tick()) {
        if (storage_reclaimed()) {
            appearance_reload();
            lv_obj_invalidate(lv_scr_act());
        }
        refresh();
    }
    if (state.page == PAGE_UTILITY && utility_tick()) refresh();
    if (debug_page() && debug_tick()) state.dirty = true;
    if (state.instrument) {
        bool busy = state.instrument->busy();
        bool changed = state.instrument->tick(lv_tick_get());
        if ((changed && !state.quick) || busy != state.instrument->busy()) state.dirty = true;
    }
    if (lv_tick_elaps(state.last_power) >= 5000) {
        update_battery();
#ifndef WB_PC
        int volume = wb_volume();
        if (state.volume != volume) { state.volume = volume; state.dirty = true; }
#endif
    }
    /* Drain the ports each pass, but repaint streaming data at most 10 Hz. */
    if (state.dirty && lv_tick_elaps(state.last_draw) >= 100)
        refresh();
}
