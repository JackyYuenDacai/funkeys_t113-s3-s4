/* Workbench controller. Keep page transitions separate from painting and I/O. */
#include "wb.h"
#include "render.h"
#include "games.h"
#include "lvgl.h"

#include <stdio.h>
#include <string.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define SET(dest, ...) snprintf((dest), sizeof(dest), __VA_ARGS__)

/* Home positions are stable. New tools only need an entry in the catalogue. */
static const enum page home[] = {
    PAGE_CAN, PAGE_SERIAL, PAGE_I2C, PAGE_GPIO,
    PAGE_LOGS, PAGE_TOOLS, PAGE_GAMES, PAGE_SETTINGS
};
static const char *const titles[] = {
    [PAGE_HOME] = "Workbench", [PAGE_CAN] = "CAN Debug", [PAGE_SERIAL] = "Serial Debug",
    [PAGE_I2C] = "I2C Tools", [PAGE_GPIO] = "GPIO", [PAGE_LOGS] = "Logs",
    [PAGE_TOOLS] = "All Tools", [PAGE_GAMES] = "Games", [PAGE_SETTINGS] = "Settings",
    [PAGE_DISPLAY] = "Boot display", [PAGE_SYSTEM] = "System info",
    [PAGE_COLORS] = "Color bars", [PAGE_BUTTONS] = "Button test", [PAGE_LOG_VIEW] = "Log preview"
};
static const enum page tools[] = {
    PAGE_CAN, PAGE_SERIAL, PAGE_I2C, PAGE_GPIO, PAGE_LOGS,
    PAGE_DISPLAY, PAGE_SYSTEM, PAGE_COLORS, PAGE_BUTTONS, PAGE_SETTINGS
};
static const char *const buttons[] = {"Up", "Down", "Left", "Right", "A", "B", "Start"};
static bool has_touch;
static struct {
    enum page page;
    bool done, from_tools, games_first, dirty;
    int tile, tool, row, count, log_pos, battery;
    uint32_t last_draw, last_power;
    char message[WB_COLS], filename[WB_COLS];
    char rows[(WB_SERIAL_BYTES + WB_BYTES_PER_ROW - 1) / WB_BYTES_PER_ROW][WB_COLS];
} state;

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
    if (debug_page())
        debug_leave();
    if (state.page == PAGE_GAMES)
        games_leave();
    state.page = page;
    state.message[0] = 0;
    state.row = state.count = 0;
    switch (page) {
    case PAGE_CAN: case PAGE_SERIAL:
        debug_enter(page);
        break;
    case PAGE_GAMES:
        games_enter();
        break;
    case PAGE_LOGS: case PAGE_LOG_VIEW: case PAGE_I2C:
    case PAGE_GPIO: case PAGE_DISPLAY: case PAGE_SYSTEM:
        load_rows();
        break;
    case PAGE_SETTINGS:
        state.games_first = wb_games_enabled();
        state.row = state.games_first;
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
    v->selected = -1;
    SET(v->title, "%s", titles[state.page]);
    SET(v->hint, "D-pad Move       A Select       B Back");
    if (debug_page()) {
        debug_view(v);
        return;
    }
    switch (state.page) {
    case PAGE_HOME:
        for (int i = 0; i < COUNT(home); i++)
            SET(v->lines[i], "%s", titles[home[i]]);
        v->selected = state.tile;
        break;
    case PAGE_TOOLS: {
        SET(v->subtitle, "Interfaces and diagnostics");
        int first = (state.tool / WB_ROWS) * WB_ROWS;
        for (int i = 0; i < WB_ROWS && i + first < COUNT(tools); i++)
            SET(v->lines[i], "%s", titles[tools[first + i]]);
        v->selected = state.tool - first;
        break;
    }
    case PAGE_SETTINGS:
        SET(v->subtitle, "Choose the default startup screen");
        SET(v->lines[0], "Workbench    %s", state.games_first ? "" : "[selected]");
        SET(v->lines[1], "Classic      %s", state.games_first ? "[selected]" : "");
        SET(v->lines[3], "Classic uses Instant Play and GMenu2X.");
        SET(v->lines[5], "Hold Start or touch at boot to open");
        SET(v->lines[6], "Workbench once from Classic mode.");
        SET(v->lines[9], "%.44s", state.message);
        v->selected = state.row;
        break;
    case PAGE_BUTTONS:
        SET(v->subtitle, "Controller input");
        SET(v->lines[3], "Last key     %.30s", state.message);
        SET(v->hint, "Press B to return");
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

static void refresh(void)
{
    struct view v = {0};
    make_view(&v);
    render_view(state.page, &v, state.battery);
    state.dirty = false;
    state.last_draw = lv_tick_get();
}

void wb_init(void)
{
    memset(&state, 0, sizeof(state));
    state.battery = wb_battery();
    render_init(has_touch);
    refresh();
}

bool wb_done(void) { return state.done; }

void wb_reopen(void)
{
    state.done = false;
    enter(PAGE_HOME);
    refresh();
}

bool wb_play_pending(void) { return state.page == PAGE_GAMES && games_pending(); }

void wb_play_selected(void)
{
    if (!wb_play_pending()) return;
    games_run();
    refresh();
    lv_obj_invalidate(lv_scr_act());
}

static void game_action(enum game_action action)
{
    if (action == GAME_HOME) wb_home();
    if (action == GAME_CLASSIC) state.done = true;
}

void wb_shutdown(void)
{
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

void wb_key(enum key key)
{
    if (state.done || wb_play_pending() || (unsigned)key >= (unsigned)COUNT(buttons))
        return;
    if (state.page == PAGE_GAMES) {
        game_action(games_key(key));
    } else if (debug_page()) {
        debug_key(key);
    } else if (state.page == PAGE_HOME) {
        if (key == WB_UP) state.tile = (state.tile + COUNT(home) - 2) % COUNT(home);
        if (key == WB_DOWN) state.tile = (state.tile + 2) % COUNT(home);
        if (key == WB_LEFT || key == WB_RIGHT) state.tile ^= 1;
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
        if (key == WB_UP || key == WB_LEFT)
            state.tool = (state.tool + COUNT(tools) - 1) % COUNT(tools);
        if (key == WB_DOWN || key == WB_RIGHT)
            state.tool = (state.tool + 1) % COUNT(tools);
        if (key == WB_A) {
            state.from_tools = true;
            enter(tools[state.tool]);
        }
    } else if (state.page == PAGE_SETTINGS) {
        if (key == WB_A) {
            int error = wb_games_first(state.row == 1);
            if (error == 0) state.games_first = state.row == 1;
            SET(state.message, "%.60s", error ? strerror(-error) : "Startup setting saved");
        } else if (key != WB_START) {
            state.row ^= 1;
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
    if (!has_touch || state.done || wb_play_pending()) return;
    if (state.page == PAGE_HOME) {
        int tile = render_tile_at(x, y);
        if (tile >= 0) {
            state.tile = tile;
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
    if (state.page == PAGE_GAMES) {
        int index = render_game_item(x, y, games_keyboard());
        if (index >= 0) {
            game_action(games_tap(index));
            if (!state.done) refresh();
        }
        return;
    }
    int row = render_row_at(x, y);
    if (row < 0) return;
    if (debug_page()) {
        debug_tap_row(row);
        refresh();
    } else if (state.page == PAGE_TOOLS) {
        int index = (state.tool / WB_ROWS) * WB_ROWS + row;
        if (index >= COUNT(tools)) return;
        state.tool = index;
        wb_key(WB_A);
    } else if (state.page == PAGE_LOGS) {
        int index = (state.row / WB_ROWS) * WB_ROWS + row;
        if (index >= state.count) return;
        state.row = index;
        wb_key(WB_A);
    } else if (state.page == PAGE_SETTINGS && row < 2) {
        state.row = row;
        wb_key(WB_A);
    }
}

void wb_tick(void)
{
    if (debug_page() && debug_tick()) state.dirty = true;
    if (lv_tick_elaps(state.last_power) >= 30000) {
        state.last_power = lv_tick_get();
        int level = wb_battery();
        if (state.battery != level) {
            state.battery = level;
            state.dirty = true;
        }
    }
    /* Drain the ports each pass, but repaint streaming data at most 10 Hz. */
    if (state.dirty && lv_tick_elaps(state.last_draw) >= 100)
        refresh();
}
