/* One system's filenames in memory at a time. Nothing from a ROM or the
 * preferences file is interpreted as an executable or a command line. */
#include "games.h"
#include "rom_scan.h"
#include "shelf.h"
#include "checkpoints.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SET(dst, ...) snprintf((dst), sizeof(dst), __VA_ARGS__)
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#ifdef WB_PC
#define ROOT "mock-sd"
#else
#define ROOT ""
#endif

enum screen {
    LIBRARY, SYSTEMS, ROMS, SEARCH, RECENT, FAVORITES, DETAILS, CHOOSE,
    MANAGE, DEFAULTS, RESULT, SAVES, SCREEN_COUNT
};
static struct {
    enum screen page, source;
    int pos[SCREEN_COUNT], system, emu, choices;
    const struct wb_system *platform;
    struct wb_emulator emus[WB_EMU_MAX];
    struct rom_list files;
    const char **hits;
    int matches, saves;
    struct checkpoint states[100];
    char rom[ROM_PATH_MAX], query[25], edit[25], message[80];
    bool pending, temporary, resume, recent_shortcut, ambiguous;
} g;

static const char *leaf(const char *s)
{
    const char *p = strrchr(s, '/');
    return p ? p + 1 : s;
}

static const struct wb_system *system_info(void) { return &wb_systems[g.system]; }
static int position(void) { return g.pos[g.page]; }
static int offset(void) { return position() / GAME_ROWS * GAME_ROWS; }
static int lookup(const char *id)
{
    for (int i = 0; i < wb_system_count; i++)
        if (!strcmp(wb_systems[i].id, id)) return i;
    return -1;
}

/* Preserve complete UTF-8 code points and keep display truncation separate
 * from the original filename used for launch and persistence. */
static void label(char *dst, size_t size, const char *s, size_t length)
{
    size_t n = length < size - 1 ? length : size - 1;
    if (n < length) {
        n -= 3;
        while (n && ((unsigned char)s[n] & 0xc0) == 0x80) n--;
    }
    for (size_t i = 0; i < n; i++)
        dst[i] = (unsigned char)s[i] < 32 ? ' ' : s[i];
    strcpy(dst + n, n < length ? "..." : "");
}

static void clear_scan(void)
{
    free(g.hits);
    g.hits = NULL;
    g.matches = 0;
    rom_free(&g.files);
}

void games_enter(void)
{
    memset(&g, 0, sizeof(g));
    const char *directory = wb_library_directory();
    if (!directory || shelf_init(directory)) {
        shelf_init(NULL);
        g.temporary = true;
    }
#ifndef WB_PC
    struct stat st;
    g.resume = !stat("/mnt/instant_play", &st) && S_ISREG(st.st_mode);
#endif
}

void games_open_recent(void)
{
    g.recent_shortcut = true;
    g.page = RECENT;
}

void games_leave(void)
{
    clear_scan();
    shelf_close();
    g.pending = false;
}

static int count(void)
{
    switch (g.page) {
    case LIBRARY: return g.resume ? 5 : 4;
    case SYSTEMS: case MANAGE: return wb_system_count;
    case ROMS: return g.matches + 1; /* search or rescan */
    case SEARCH: return 40;
    case RECENT: case FAVORITES: return shelf_count(g.page == FAVORITES);
    case DETAILS: return g.saves ? 6 : 4;
    case SAVES: return g.saves;
    case CHOOSE: return g.choices;
    case DEFAULTS: return g.choices + 1;
    case RESULT: return 1;
    default: return 0;
    }
}

static void show(enum screen screen)
{
    g.page = screen;
    int n = count();
    if (position() >= n) g.pos[screen] = n ? n - 1 : 0;
}

static bool contains(const char *s, const char *query)
{
    for (; *s; s++) {
        int i = 0;
        while (query[i] && s[i]) {
            int c = (unsigned char)s[i];
            if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
            if (c != query[i]) break;
            i++;
        }
        if (!query[i]) return true;
    }
    return !*query;
}

static void filter(void)
{
    g.matches = 0;
    for (size_t i = 0; i < g.files.count; i++)
        if (contains(leaf(g.files.paths[i]), g.query))
            g.hits[g.matches++] = g.files.paths[i];
    g.pos[ROMS] = g.matches ? 1 : 0;
    show(ROMS);
}

static void scan(void)
{
    clear_scan();
    char dir[256];
    SET(dir, "%s%s", ROOT, system_info()->dir);
    int rc = rom_scan(&g.files, dir, g.system, wb_rom_matches);
    if (!rc && g.files.count) {
        g.hits = malloc(g.files.count * sizeof(*g.hits));
        if (!g.hits) {
            clear_scan();
            rc = -ENOMEM;
        }
    }
    if (rc < 0) SET(g.message, "Cannot read folder: %.40s", strerror(-rc));
    g.query[0] = 0;
    filter();
}

static void load_choices(const char *path, const char *preferred)
{
    const char *file = path ? leaf(path) : NULL;
    /* Older cards may have DS titles in PS1. Keep the folder for paths and
     * bookmarks but use the title's platform for emulator preferences. */
    g.platform = &wb_systems[wb_rom_platform(g.system, file)];
    g.choices = wb_emulators(g.system, file, ROOT, g.emus, WB_EMU_MAX);
    if (g.choices < 0) g.choices = 0;
    int best = -1;
    g.emu = 0;
    for (int i = 0; i < g.choices; i++) {
        const struct wb_emulator *e = &g.emus[i];
        int score = !e->available ? -1 : preferred && !strcmp(e->id, preferred) ? 3 :
            !strcmp(e->id, shelf_default(g.platform->id)) ? 2 : 1;
        if (score > best) {
            best = score;
            g.emu = i;
        }
    }
}

static void find_saves(void)
{
    g.saves = 0;
    g.ambiguous = false;
    g.pos[SAVES] = 0;
    if (g.choices && !g.resume && g.emus[g.emu].available) {
        char rom[ROM_PATH_MAX + 256];
        SET(rom, "%s/%s", system_info()->dir, g.rom);
        g.emus[g.emu].checkpoint = 0;
        g.saves = checkpoints(ROOT, g.emus[g.emu].core, rom, g.states, &g.ambiguous);
    }
}

static void details(const char *path, const char *emulator)
{
    g.source = g.page;
    SET(g.rom, "%s", path);
    load_choices(path, emulator);
    find_saves();
    g.pos[DETAILS] = 0;
    show(DETAILS);
}

static bool ready(void) { return g.choices && g.emus[g.emu].available; }
static bool favorite(void) { return shelf_favorite(system_info()->id, g.rom); }
static bool is_default(int i)
{
    return i >= 0 && i < g.choices && !strcmp(g.emus[i].id, shelf_default(g.platform->id));
}

static void remember(int index)
{
    if (index >= 0 && !g.emus[index].available) {
        SET(g.message, "Emulator not installed");
        return;
    }
    int rc = shelf_set_default(g.platform->id, index < 0 ? "" : g.emus[index].id);
    if (rc) SET(g.message, "Cannot save: %.46s", strerror(-rc));
    else SET(g.message, "Default updated%s", g.temporary ? " for this session" : "");
}

bool games_pending(void) { return g.pending; }
bool games_keyboard(void) { return g.page == SEARCH; }

bool games_run(void)
{
    if (!g.pending) return false;
    g.pending = false;
    char path[ROM_PATH_MAX + 256];
    SET(path, "%s%s/%s", ROOT, system_info()->dir, g.rom);
    int result = wb_play(&g.emus[g.emu], path, g.message, sizeof(g.message));
    if (result < 0) {
        find_saves();
        show(DETAILS);
        return false;
    }
    int rc = shelf_recent(system_info()->id, g.rom, g.emus[g.emu].id);
    if (rc) SET(g.message, "Could not update recent games");
    if (g.source == RECENT) g.pos[RECENT] = 0;
    if (result == WB_PLAY_HOME) return true;
#ifdef WB_PC
    show(RESULT);
#else
    show(g.source);
#endif
    return false;
}

static enum game_action back(void)
{
    switch (g.page) {
    case LIBRARY: return GAME_HOME;
    case RECENT:
        if (g.recent_shortcut) return GAME_HOME;
        show(LIBRARY);
        break;
    case ROMS: clear_scan(); show(SYSTEMS); break;
    case SEARCH: show(ROMS); break;
    case DETAILS: show(g.source); break;
    case SAVES: case RESULT: case CHOOSE: show(DETAILS); break;
    case DEFAULTS: show(MANAGE); break;
    default: show(LIBRARY); break;
    }
    return GAME_STAY;
}

const char *games_key_name(int i)
{
    static const char *const keys[] = {
        "A","B","C","D","E","F","G","H", "I","J","K","L","M","N","O","P",
        "Q","R","S","T","U","V","W","X", "Y","Z","0","1","2","3","4","5",
        "6","7","8","9","Space","Del","Clear","Find"
    };
    return keys[i];
}

static void search_key(int i)
{
    size_t n = strlen(g.edit);
    if (i == 39) {
        SET(g.query, "%s", g.edit);
        filter();
    } else if (i == 38) {
        g.edit[0] = 0;
    } else if (i == 37) {
        if (n) g.edit[n - 1] = 0;
    } else if (n + 1 < sizeof(g.edit)) {
        g.edit[n] = i == 36 ? ' ' : games_key_name(i)[0];
        g.edit[n + 1] = 0;
    }
}

static enum game_action select_item(void)
{
    int i = position();
    if (!count()) return back();
    switch (g.page) {
    case LIBRARY: {
        static const enum screen pages[] = {SYSTEMS, RECENT, FAVORITES, MANAGE};
        if (i == COUNT(pages)) return g.resume ? GAME_RESUME : GAME_STAY;
        show(pages[i]);
        break;
    }
    case SYSTEMS: g.system = i; scan(); break;
    case MANAGE:
        g.system = i;
        load_choices(NULL, NULL);
        g.pos[DEFAULTS] = is_default(g.emu) ? g.emu + 1 : 0;
        show(DEFAULTS);
        break;
    case DEFAULTS: remember(i - 1); break;
    case SEARCH: search_key(i); break;
    case ROMS:
        if (i) details(g.hits[i - 1], NULL);
        else if (!g.files.count) scan();
        else {
            SET(g.edit, "%s", g.query);
            g.pos[SEARCH] = 0;
            show(SEARCH);
        }
        break;
    case FAVORITES: case RECENT: {
        const struct shelf_game *entry = shelf_get(g.page == FAVORITES, i);
        int sys = entry ? lookup(entry->system) : -1;
        if (sys < 0) SET(g.message, "Unknown system");
        else {
            g.system = sys;
            details(entry->path, entry->emulator);
        }
        break;
    }
    case SAVES:
        g.emus[g.emu].checkpoint = g.states[i].slot + 1;
        g.pending = true;
        break;
    case DETAILS:
        if (g.saves) {
            if (i == 1) { show(SAVES); break; }
            if (i == 0 || i == 2) {
                g.emus[g.emu].checkpoint = i ? -1 : g.states[0].slot + 1;
                g.pending = true;
                break;
            }
            i -= 2;
        }
        if (i == 0 && g.resume) return GAME_RESUME;
        if (i == 0 && ready()) {
            g.pending = true;
        } else if (i <= 1) {
            g.pos[CHOOSE] = g.emu;
            show(CHOOSE);
        } else if (i == 2) {
            int rc = shelf_toggle(system_info()->id, g.rom);
            if (rc) SET(g.message, "Favorite unavailable: %.42s", strerror(-rc));
        } else if (ready()) {
            remember(is_default(g.emu) ? -1 : g.emu);
        } else {
            SET(g.message, "Choose an installed emulator first");
        }
        break;
    case CHOOSE:
        if (!g.emus[i].available) {
            SET(g.message, "Missing: %.50s", leaf(g.emus[i].core ? g.emus[i].core : g.emus[i].exe));
        } else {
            g.emu = i;
            find_saves();
            g.pos[DETAILS] = 0;
            show(DETAILS);
        }
        break;
    case RESULT: show(g.source); break;
    default: break;
    }
    return GAME_STAY;
}

enum game_action games_key(enum key key)
{
    g.message[0] = 0;
    if (key == WB_B) return back();
    if (key == WB_A) return select_item();
    if (key == WB_START) {
        if (g.page == ROMS && g.files.count) {
            SET(g.edit, "%s", g.query);
            g.pos[SEARCH] = 0;
            show(SEARCH);
        } else if (g.page == ROMS) scan();
        else if (g.page == SEARCH) search_key(39);
        return GAME_STAY;
    }
    int step = key == WB_LEFT || key == WB_UP ? -1 : 1;
    bool across = key == WB_LEFT || key == WB_RIGHT;
    int n = count(), i = position();
    if (n <= 1) return GAME_STAY;
    if (g.page == SEARCH) {
        i = across ? (i / 8 * 8 + (i % 8 + step + 8) % 8) : (i + step * 8 + n) % n;
    } else if (across && n > GAME_ROWS) {
        int pages = (n + GAME_ROWS - 1) / GAME_ROWS;
        i = ((i / GAME_ROWS + step + pages) % pages) * GAME_ROWS + i % GAME_ROWS;
        if (i >= n) i = n - 1;
    } else {
        i = (i + step + n) % n;
    }
    g.pos[g.page] = i;
    return GAME_STAY;
}

enum game_action games_tap(int item)
{
    if (!count() && item == 0) return back();
    int i = (g.page == SEARCH ? 0 : offset()) + item;
    if (item < 0 || i >= count()) return GAME_STAY;
    g.pos[g.page] = i;
    return games_key(WB_A);
}

static void card(struct view *v, int row, enum game_icon icon, const char *title,
                 const char *detail, const char *tag)
{
    struct game_card *item = &v->cards[row];
    item->icon = icon;
    label(v->lines[row], WB_COLS, title, strlen(title));
    label(item->detail, sizeof(item->detail), detail, strlen(detail));
    SET(item->tag, "%s", tag);
}

static void game_title(char *dest, size_t size, const char *path)
{
    const char *name = leaf(path), *dot = strrchr(name, '.');
    label(dest, size, name, dot ? (size_t)(dot - name) : strlen(name));
}

/* Called only on entry to Home, after the library has been closed. */
void games_last_title(char *dest, size_t size)
{
    *dest = 0;
    const char *dir = wb_library_directory();
    if (!dir) return;
    if (!shelf_init(dir)) {
        const struct shelf_game *last = shelf_get(false, 0);
        if (last) game_title(dest, size, last->path);
    }
    shelf_close();
}

static void title_card(struct view *v, int row, int system, const char *path)
{
    const char *name = leaf(path);
    const char *ext = strrchr(name, '.');
    bool star = system >= 0 && shelf_favorite(wb_systems[system].id, path);
    char folder[96], title[WB_COLS];
    game_title(title, sizeof(title), path);
    if (g.page == ROMS && name > path)
        label(folder, sizeof(folder), path, (size_t)(name - path - 1));
    else
        SET(folder, "%s", system >= 0 ? wb_systems[wb_rom_platform(system, name)].name : "Unknown system");
    card(v, row, star ? GI_STAR : GI_ROM, title, folder, ext ? ext + 1 : "");
}

static void library(struct view *v)
{
    char number[16];
    SET(v->title, "Game library");
    SET(v->subtitle, "%s", g.temporary ? "Changes last for this session" : "Choose a collection");
    SET(number, "%d systems", wb_system_count);
    card(v, 0, GI_PAD, "Browse ROMs", "Find games by system and title", number);
    SET(number, "%d", shelf_count(false));
    card(v, 1, GI_CLOCK, "Recently played", "Open with the last emulator used", number);
    SET(number, "%d", shelf_count(true));
    card(v, 2, GI_STAR, "Favorites", "Your saved games across all systems", number);
    card(v, 3, GI_CPU, "Emulators", "Check installations and set defaults", "");
    if (g.resume)
        card(v, 4, GI_PLAY, "Resume Instant Play", "Continue the pending game first", "");
}

static void save_card(struct view *v, int row, int index, bool resume)
{
    const struct checkpoint *s = &g.states[index];
    char name[32], date[40] = "Saved game", detail[80];
    if (s->slot == 99) SET(name, "Auto checkpoint");
    else SET(name, "Save slot %d", s->slot + 1);
    struct tm *when = localtime(&s->modified);
    if (when) strftime(date, sizeof(date), "%Y-%m-%d  %H:%M", when);
    SET(detail, "%s   %s", name, date);
    card(v, row, resume ? GI_PLAY : GI_CLOCK, resume ? "Continue" : name,
         resume ? detail : date, s->slot == 99 ? "Auto" : "Manual");
}

static void details_view(struct view *v)
{
    const struct wb_emulator *e = &g.emus[g.emu];
    game_title(v->title, sizeof(v->title), g.rom);
    label(v->subtitle, sizeof(v->subtitle), g.rom, strlen(g.rom));
    if (g.page == RESULT) {
        SET(v->title, "Simulated launch");
        card(v, 0, GI_BACK, "Return to games", "No emulator was started on this PC", "");
        card(v, 2, GI_ROM, leaf(g.rom), g.platform->name, "ROM");
        card(v, 3, GI_CPU, e->name, e->exe, "Emulator");
        if (e->core) card(v, 4, GI_LAYER, leaf(e->core), e->core, "Core");
        return;
    }
    int extra = g.saves ? 2 : 0;
    if (g.saves) {
        char badge[12];
        SET(badge, "%d", g.saves);
        save_card(v, 0, 0, true);
        card(v, 1, GI_CLOCK, "Browse saves", "Choose a checkpoint or save slot", badge);
        card(v, 2, GI_REFRESH, "Start new game", "Boot the ROM and keep in-game saves", "");
    } else if (g.resume)
        card(v, 0, GI_PLAY, "Resume pending session", "Finish Instant Play before starting a different ROM", "");
    else if (g.ambiguous)
        card(v, 0, GI_WARN, "Play", "Shared checkpoint skipped. New slots are separate.", "");
    else if (ready())
        card(v, 0, GI_PLAY, g.pending ? "Starting..." : "Play", e->name, g.platform->id);
    else
        card(v, 0, GI_WARN, "Emulator required", "See compatible emulators and missing files", "");
    card(v, 1 + extra, GI_CPU, "Choose emulator", g.choices ? e->name : "No match for this file",
         ready() && is_default(g.emu) ? "Default" : "");
    card(v, 2 + extra, GI_STAR, favorite() ? "Remove from favorites" : "Add to favorites",
         "Available from the library", "");
    card(v, 3 + extra, GI_CHECK, is_default(g.emu) ? "Clear system default" : "Use as system default",
         g.platform->name, "");
}

static void emulator_card(struct view *v, int row, int index)
{
    if (index < 0) {
        card(v, row, GI_REFRESH, "Automatic", "First installed match for each ROM",
             *shelf_default(g.platform->id) ? "" : "Default");
        return;
    }
    const struct wb_emulator *e = &g.emus[index];
    const char *badge = !e->available ? "Missing" : is_default(index) ? "Default" :
                        g.page == CHOOSE && index == g.emu ? "Selected" : "Installed";
    card(v, row, e->core ? GI_LAYER : GI_CPU, e->name, e->core ? e->core : e->exe, badge);
    v->cards[row].unavailable = !e->available;
}

void games_view(struct view *v)
{
    int n = count();
    int first = offset();
    v->selected = n ? position() - first : -1;
    SET(v->hint, "%s", n > GAME_ROWS ? "Up/down Move    < > Page    A Open    B Back" :
                                      "Up/down Move      A Select      B Back");
    if (n > GAME_ROWS)
        SET(v->indicator, "%d / %d", first / GAME_ROWS + 1, (n + GAME_ROWS - 1) / GAME_ROWS);
    switch (g.page) {
    case LIBRARY:
        library(v);
        break;
    case SYSTEMS: case MANAGE:
        SET(v->title, "%s", g.page == SYSTEMS ? "Browse systems" : "Emulators");
        SET(v->subtitle, "%s", g.page == SYSTEMS ? "Choose a ROM folder" : "Set the preferred emulator for a system");
        for (int r = 0; r < GAME_ROWS && first + r < n; r++) {
            const struct wb_system *s = &wb_systems[first + r];
            const char *id = shelf_default(s->id);
            card(v, r, g.page == SYSTEMS ? GI_PAD : GI_CPU, s->name,
                 g.page == SYSTEMS ? s->dir : *id ? id : "Automatic", s->id);
        }
        break;
    case ROMS:
        SET(v->title, "%s", system_info()->name);
        SET(v->subtitle, "%d ROM%s%s%s%s", g.matches, g.matches == 1 ? "" : "s",
            *g.query ? " matching " : "", g.query, g.files.truncated ? " (partial scan)" : "");
        for (int r = 0; r < GAME_ROWS && first + r < n; r++) {
            int i = first + r;
            if (i) title_card(v, r, g.system, g.hits[i - 1]);
            else if (!g.files.count)
                card(v, 0, GI_REFRESH, "Rescan folder", system_info()->dir, "");
            else
                card(v, 0, GI_SEARCH, *g.query ? "Edit search" : "Search titles", system_info()->dir, "Start");
        }
        if (!g.files.count)
            card(v, 2, GI_WARN, "No supported ROMs",
                 !strcmp(system_info()->id, "n64") ? "Miyoo64 needs matching US ROMs. Unzip first." :
                 "Add game files to this system folder.", "");
        break;
    case SEARCH:
        SET(v->title, "Find a game");
        SET(v->subtitle, "%s_", g.edit);
        SET(v->hint, "A Type    Start Find    B Cancel");
        v->keyboard = true;
        v->selected = position();
        break;
    case RECENT: case FAVORITES:
        SET(v->title, "%s", g.page == RECENT ? "Recently played" : "Favorites");
        SET(v->subtitle, "%d game%s", n, n == 1 ? "" : "s");
        if (!n) {
            card(v, 0, GI_BACK, g.recent_shortcut ? "Back to Startup" : "Back to library", g.page == RECENT ?
                 "Games appear here after you play." : "Choose Add to favorites on a game.", "");
            v->selected = 0;
        }
        for (int r = 0; r < GAME_ROWS && first + r < n; r++) {
            const struct shelf_game *s = shelf_get(g.page == FAVORITES, first + r);
            title_card(v, r, lookup(s->system), s->path);
        }
        break;
    case CHOOSE: case DEFAULTS:
        SET(v->title, "%s", g.page == CHOOSE ? "Choose emulator" : "Default emulator");
        if (g.page == CHOOSE) game_title(v->subtitle, sizeof(v->subtitle), g.rom);
        else SET(v->subtitle, "%s", system_info()->name);
        for (int r = 0; r < GAME_ROWS && first + r < n; r++)
            emulator_card(v, r, first + r - (g.page == DEFAULTS));
        if (!n) card(v, 0, GI_WARN, "No compatible emulator", "Press B to return", "");
        break;
    case SAVES:
        SET(v->title, "Browse saves");
        game_title(v->subtitle, sizeof(v->subtitle), g.rom);
        for (int r = 0; r < GAME_ROWS && first + r < n; r++)
            save_card(v, r, first + r, false);
        break;
    case DETAILS: case RESULT:
        details_view(v);
        break;
    default: break;
    }
    if (*g.message) SET(v->subtitle, "%s", g.message);
    if (g.pending) {
        const struct wb_emulator *e = &g.emus[g.emu];
        v->loading = true;
        game_title(v->lines[0], sizeof(v->lines[0]), g.rom);
        SET(v->subtitle, "%s  /  %s", g.platform->name, e->name);
        SET(v->hint, "%s", e->checkpoint > 0 ? "Restoring checkpoint" :
            e->checkpoint < 0 ? "Starting new game" : "Loading game");
    }
    if (g.saves && (g.pending ? g.emus[g.emu].checkpoint > 0 : g.page == DETAILS && position() == 0) &&
        !strcmp(g.emus[g.emu].id, "lr-fceumm"))
        SET(v->hint, "%s    Paused? Press Start or DS4 Options",
            g.pending ? "Restoring checkpoint" : "A Continue    B Back");
}
