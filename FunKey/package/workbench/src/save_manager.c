#include "save_manager.h"
#include "save_storage.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define SET(dst, ...) snprintf(dst, sizeof(dst), __VA_ARGS__)
#ifndef SD_ROOT
#define SD_ROOT "/mnt"
#endif

#ifndef WB_PC
#include <glib.h>
static GThread *task;
static gint finished;
#else
/* Exercise the same picker, verification and undo flow using small in-memory
 * save slots. No simulator operation touches the user's files. */
static const char *const demo_paths[] = {
    "FunKey/drastic/savestates/Drift_0.dss", "FunKey/drastic/backup/Drift.dsv", "Game Boy/Orbits.sav"
};
struct demo_session { char name[SAVE_NAME]; uint64_t sizes[3]; bool bad; };
static struct demo_session demo[32] = {
    {"Session-Damaged", {100,0,0}, true},
    {"Session-Demo", {185012,8192,512}, false}
};
static int used = 2;
static uint64_t live[] = {196820,8192,1024};
static struct save_entry slots[32], entries[3];

void save_free(struct save_list *list) { *list = (struct save_list){0}; }
int save_sessions(const char *mount, struct save_list *out)
{
    (void)mount;
    for (int i = 0; i < used; i++) slots[i].path = demo[used-1-i].name;
    *out = (struct save_list){slots, used};
    return 0;
}
int save_create(const char *mount, char session[SAVE_NAME])
{
    (void)mount;
    if (used == 32) return -ENOSPC;
    SET(demo[used].name, "Session-Demo-%02d", used);
    memcpy(demo[used].sizes, live, sizeof(live));
    strcpy(session, demo[used++].name);
    return 3;
}
int save_verify(const char *mount, const char *session, struct save_list *out)
{
    (void)mount;
    for (int i = 0; i < used; i++) {
        if (strcmp(demo[i].name, session)) continue;
        if (demo[i].bad) return -EBADMSG;
        out->items = entries;
        for (int j = 0; j < 3; j++) {
            if (!demo[i].sizes[j]) continue;
            entries[out->count++] = (struct save_entry){
                .path=(char *)demo_paths[j], .bytes=demo[i].sizes[j]
            };
        }
        return 0;
    }
    return -ENOENT;
}
int save_restore(const char *mount, const char *session, const struct save_entry *item,
                 char undo[SAVE_NAME])
{
    (void)mount;
    (void)session;
    if (used == 32) return -ENOSPC;
    for (int i = 0; i < 3; i++) {
        if (strcmp(item->path, demo_paths[i])) continue;
        SET(demo[used].name, "Undo-Demo-%02d", used);
        demo[used].sizes[i] = live[i];
        strcpy(undo, demo[used++].name);
        live[i] = item->bytes;
        return 0;
    }
    return -ENOENT;
}
#endif

static enum { SESSIONS, CONTENTS, REVIEW } screen;
static enum { IDLE, LIST, CREATE, VERIFY, RESTORE } job;
static struct save_list sessions, files;
static int selected, session_row, file_row, path_page;
static char notice[72];
enum { ROWS = WB_ROWS - 1 };

static const char *failure(int rc)
{
    switch (-rc) {
    case ENODEV: return "SD data unavailable";
    case ENOSPC: return "Not enough space for a safe copy";
    case E2BIG: return "Save count or folder depth limit reached";
    case EBADMSG: return "Verification failed. Check backup files.";
    case ENODATA: return "No checksums. Manual recovery only.";
    case ENOENT: return "Backup or save is missing";
    case EINVAL: return "Invalid path or unsafe destination";
    case EBUSY: return "Save changed during restore. Try again.";
    default: return "SD error. Check the card and try again.";
    }
}

static void reload(const char *focus)
{
    screen = SESSIONS;
    selected = 0;
    save_free(&files);
    save_free(&sessions);
    int rc = save_sessions(SD_ROOT, &sessions);
    if (rc < 0) SET(notice, "%s", failure(rc));
    if (focus && *focus)
        for (int i = 0; i < sessions.count; i++)
            if (!strcmp(sessions.items[i].path, focus)) selected = i+1;
}

static void work(void)
{
    char name[SAVE_NAME] = "";
    notice[0] = 0;
    if (job == LIST) reload(NULL);
    else if (job == CREATE) {
        int count = save_create(SD_ROOT, name);
        if (count < 0) SET(notice, "%s", failure(count));
        else if (!count) SET(notice, "No saves found on the SD card");
        else {
            SET(notice, "%d files backed up and verified", count);
            reload(name);
        }
    } else if (job == VERIFY) {
        save_free(&files);
        int rc = save_verify(SD_ROOT, sessions.items[session_row-1].path, &files);
        if (rc < 0) {
            screen = SESSIONS;
            selected = session_row;
            SET(notice, "%s", failure(rc));
        }
        else { screen = CONTENTS; selected = 0; }
    } else {
        int rc = save_restore(SD_ROOT, sessions.items[session_row-1].path,
                              &files.items[file_row], name);
        if (rc < 0) SET(notice, "%s", failure(rc));
        else SET(notice, "%s", *name ? "Restored. Undo snapshot selected." : "Save restored");
        reload(name);
    }
}

#ifndef WB_PC
static gpointer worker(gpointer data)
{
    (void)data;
    work();
    g_atomic_int_set(&finished, 1);
    return NULL;
}
#endif

/* The worker owns both lists and all navigation state until joined. During
 * that time the UI reads only the immutable job ID. */
static void start(void)
{
#ifndef WB_PC
    g_atomic_int_set(&finished, 0);
    task = g_thread_new("save-manager", worker, NULL);
#endif
}

void save_manager_open(void)
{
    job = LIST;
    start();
}

void save_manager_close(void)
{
#ifndef WB_PC
    if (task) { g_thread_join(task); task = NULL; }
#endif
    save_free(&files);
    save_free(&sessions);
    job = IDLE;
}

bool save_manager_tick(void)
{
    if (job == IDLE) return false;
#ifdef WB_PC
    work();
#else
    if (!g_atomic_int_get(&finished)) return false;
    g_thread_join(task);
    task = NULL;
#endif
    job = IDLE;
    return true;
}

static int count(void) { return screen == SESSIONS ? sessions.count + 1 : files.count; }

/* Advance only at UTF-8 boundaries, including when splitting long paths. */
static const char *part(char *dst, const char *src, size_t width)
{
    size_t n = strlen(src);
    if (n > width) n = width;
    while (n && ((unsigned char)src[n] & 0xc0) == 0x80) n--;
    if (dst) {
        memcpy(dst, src, n);
        dst[n] = 0;
    }
    return src + n;
}

static int path_pages(struct view *v)
{
    const char *path = files.items[file_row].path;
    int pages = 0;
    while (*path) {
        for (int i = 0; i < 5 && *path; i++)
            path = part(v && pages == path_page ? v->lines[i] : NULL, path, 38);
        pages++;
    }
    return pages;
}

bool save_manager_key(enum key k)
{
    if (job != IDLE) return false;
    notice[0] = 0;
    if (screen == REVIEW) {
        if (k == WB_B || (k == WB_A && !selected)) {
            screen = CONTENTS;
            selected = file_row;
        } else if (k == WB_UP || k == WB_DOWN) selected ^= 1;
        else if (k == WB_LEFT && path_page) path_page--;
        else if (k == WB_RIGHT && path_page+1 < path_pages(NULL)) path_page++;
        else if (k == WB_A) { job = RESTORE; start(); }
    } else if (k == WB_B) {
        if (screen == SESSIONS) return true;
        screen = SESSIONS;
        selected = session_row;
        save_free(&files);
    } else if (k == WB_A) {
        if (screen == SESSIONS) {
            session_row = selected;
            job = selected ? VERIFY : CREATE;
            start();
        } else {
            file_row = selected;
            selected = path_page = 0;
            screen = REVIEW;
        }
    } else if (k == WB_START) {
        job = screen == CONTENTS ? VERIFY : LIST;
        start();
    } else {
        int step = k == WB_UP ? -1 : k == WB_DOWN ? 1 : k == WB_LEFT ? -ROWS : ROWS;
        selected += step;
        if (selected < 0) selected = 0;
        if (selected >= count()) selected = count()-1;
    }
    return false;
}

void save_manager_tap(int row)
{
    if (job != IDLE || row < 0 || row >= ROWS) return;
    if (screen == REVIEW) {
        if (row == 7) save_manager_key(WB_B);
        if (row == 8) selected = 1; /* Explicit A required, even after repeated taps. */
        return;
    }
    int index = selected / ROWS * ROWS + row;
    if (index >= count()) return;
    selected = index;
    save_manager_key(WB_A);
}

void save_manager_view(struct view *v)
{
    SET(v->title, "Save manager");
    v->selected = -1;
    if (job != IDLE) {
        static const char *const pending[] = {"", "Reading snapshots...", "Copying and verifying...",
                                             "Verifying all files...", "Checking and restoring..."};
        SET(v->subtitle, "%s", pending[job]);
        SET(v->hint, "Keep the SD card inserted");
        return;
    }
    if (screen == REVIEW) {
        SET(v->title, "Restore this save?");
        int pages = path_pages(v);
        SET(v->subtitle, "%llu bytes   /   Path %d of %d",
            (unsigned long long)files.items[file_row].bytes, path_page+1, pages);
        SET(v->lines[5], "Existing save gets an Undo backup.");
        SET(v->lines[7], "Cancel");
        SET(v->lines[8], "Restore file");
        v->selected = selected + 7;
        SET(v->hint, "%sA Confirm     B Cancel", pages > 1 ? "Left / right path     " : "");
        return;
    }
    bool list = screen == SESSIONS;
    int first = selected / ROWS * ROWS;
    if (list) {
#ifdef WB_PC
        SET(v->subtitle, "Simulated snapshots    /    %d", sessions.count);
#else
        SET(v->subtitle, "/mnt/Save backups    /    %d snapshots", sessions.count);
#endif
        SET(v->hint, "A Select    Start Refresh    B Back");
    } else {
        SET(v->subtitle, "Verified %d    /    %s", files.count, sessions.items[session_row-1].path);
        SET(v->hint, "A Review file    Start Verify    B Back");
    }
    for (int i = 0; i < ROWS && i + first < count(); i++) {
        int index = i + first;
        if (!index && list) SET(v->lines[i], "Create verified backup");
        else if (list) part(v->lines[i], sessions.items[index-1].path, 44);
        else {
            const char *path = files.items[index].path;
            const char *name = strrchr(path, '/');
            part(v->lines[i], name ? name+1 : path, 44);
        }
    }
    v->selected = selected % ROWS;
    if (*notice) SET(v->lines[9], "%.60s", notice);
    else if (count() > ROWS)
        SET(v->lines[9], "Page %d / %d    Left / right pages", first/ROWS+1, (count()+ROWS-1)/ROWS);
    else if (list) SET(v->lines[9], "Select a snapshot to verify and browse");
    else part(v->lines[9], files.items[selected].path, 44);
}
