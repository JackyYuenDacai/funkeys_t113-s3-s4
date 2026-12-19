/* Only IDs and names go onto the card. Resolve them against the running
 * build's catalog and current ROM listing before every launch. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "shelf.h"
#include "rom_scan.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <io.h>
#include <process.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

enum kind { FAVORITE, RECENT, DEFAULT, KINDS };
enum { MAX_FAVORITES = 64, ID_SIZE = 64, LINE_SIZE = ROM_PATH_MAX + 2 * ID_SIZE + 8 };
static const int capacity[KINDS] = { MAX_FAVORITES, 12, 32 };
static const char tags[] = "FRD";
static char filename[4096];
static struct list {
    int n;
    struct shelf_game *entry[MAX_FAVORITES];
} lists[KINDS];

static bool valid_id(const char *s)
{
    const char *chars = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-";
    return s && *s && strlen(s) < ID_SIZE && s[strspn(s, chars)] == '\0';
}

static bool valid_rom(const char *s)
{
    if (!s || !*s || strlen(s) >= ROM_PATH_MAX) return false;
    const char *start = s;
    for (;; s++) {
        unsigned char ch = (unsigned char)*s;
        if (ch == '/' || !ch) {
            if (s == start || (s - start == 1 && start[0] == '.') ||
                (s - start == 2 && !memcmp(start, "..", 2))) return false;
            if (!ch) return true;
            start = s + 1;
        } else if (ch < ' ' || ch == 127 || ch == '\\' || ch == ':') {
            return false;
        }
    }
}

static int find(enum kind kind, const char *system, const char *path)
{
    if (!system || !path) return -1;
    for (int i = 0; i < lists[kind].n; i++) {
        const struct shelf_game *g = lists[kind].entry[i];
        if (!strcmp(g->system, system) && !strcmp(g->path, path)) return i;
    }
    return -1;
}

/* Exact-size allocation keeps empty shelves inexpensive on the handheld. */
static struct shelf_game *make_game(const char *system, const char *path, const char *emu)
{
    size_t a = strlen(system) + 1, b = strlen(path) + 1, c = strlen(emu) + 1;
    struct shelf_game *g = malloc(sizeof(*g) + a + b + c);
    if (!g) return NULL;
    char *s = (char *)(g + 1);
    g->system = memcpy(s, system, a);
    g->path = memcpy(s + a, path, b);
    g->emulator = memcpy(s + a + b, emu, c);
    return g;
}

#ifdef _WIN32
static bool wide(const char *name, wchar_t dest[4096])
{
    return MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, dest, 4096) != 0;
}
#endif

/* Write a new file on the same volume. Never truncate a good history if an
 * SD card is full, disconnected or read-only. */
static int save(void)
{
    if (!*filename) return 0;
    char tmp[sizeof(filename) + 32];
#ifdef _WIN32
    wchar_t src[4096], dst[4096];
    snprintf(tmp, sizeof(tmp), "%s.%u.tmp", filename, (unsigned)_getpid());
    if (!wide(filename, dst) || !wide(tmp, src)) return -ENAMETOOLONG;
    FILE *f = _wfopen(src, L"wbx");
    if (!f) return -errno;
#else
    snprintf(tmp, sizeof(tmp), "%s.XXXXXX", filename);
    int fd = mkstemp(tmp);
    if (fd < 0) return -errno;
    FILE *f = fdopen(fd, "wb");
    if (!f) {
        int rc = -errno;
        close(fd);
        unlink(tmp);
        return rc;
    }
#endif
    int rc = 0;
    for (int k = 0; k < KINDS && !rc; k++) {
        for (int i = 0; i < lists[k].n; i++) {
            const struct shelf_game *g = lists[k].entry[i];
            if (fprintf(f, "%c\t%s\t%s\t%s\n", tags[k], g->system, g->emulator, g->path) < 0) {
                rc = -EIO;
                break;
            }
        }
    }
    if (!rc && fflush(f)) rc = -errno;
#ifdef _WIN32
    if (!rc && _commit(_fileno(f))) rc = -errno;
#else
    if (!rc && fsync(fd)) rc = -errno;
#endif
    if (fclose(f) && !rc) rc = -errno;
#ifdef _WIN32
    if (!rc && !MoveFileExW(src, dst, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        rc = -EIO;
    if (rc) _wremove(src);
#else
    if (!rc && rename(tmp, filename)) rc = -errno;
    if (rc) unlink(tmp);
#endif
    return rc;
}

/* Records are newest first. Ignore malformed, duplicate and excess rows. */
static int load_row(char *row)
{
    const char *tag = *row ? strchr(tags, row[0]) : NULL;
    if (!tag || row[1] != '\t') return 0;
    enum kind kind = (enum kind)(tag - tags);
    struct list *l = &lists[kind];
    if (l->n == capacity[kind]) return 0;
    char *system = row + 2, *emu = strchr(system, '\t');
    if (!emu) return 0;
    *emu++ = 0;
    char *path = strchr(emu, '\t');
    if (!path) return 0;
    *path++ = 0;
    if (!valid_id(system) || (kind == FAVORITE ? *emu != 0 : !valid_id(emu)) ||
        (kind == DEFAULT ? *path != 0 : !valid_rom(path)) || find(kind, system, path) >= 0)
        return 0;
    struct shelf_game *g = make_game(system, path, emu);
    if (!g) return -ENOMEM;
    l->entry[l->n++] = g;
    return 0;
}

void shelf_close(void)
{
    for (int i = 0; i < KINDS; i++)
        while (lists[i].n) free(lists[i].entry[--lists[i].n]);
    filename[0] = 0;
}

int shelf_init(const char *directory)
{
    shelf_close();
    if (!directory) return 0;
    if (!*directory) return -EINVAL;
    if (snprintf(filename, sizeof(filename), "%s/library.tsv", directory) >= (int)sizeof(filename)) {
        filename[0] = 0;
        return -ENAMETOOLONG;
    }
#ifdef _WIN32
    wchar_t src[4096];
    if (!wide(filename, src)) return -EINVAL;
    FILE *f = _wfopen(src, L"rb");
    if (!f) return errno == ENOENT ? 0 : -errno;
#else
    int fd = open(filename, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return errno == ENOENT ? 0 : -errno;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        return -EINVAL;
    }
    FILE *f = fdopen(fd, "rb");
    if (!f) {
        int rc = -errno;
        close(fd);
        return rc;
    }
#endif
    char row[LINE_SIZE];
    int c, n = 0, rc = 0, remaining = 128 * LINE_SIZE;
    while (remaining-- > 0 && (c = fgetc(f)) != EOF) {
        if (c == '\n') {
            if (n < LINE_SIZE) {
                if (n && row[n-1] == '\r') n--;
                row[n] = 0;
                rc = load_row(row);
                if (rc) break;
            }
            n = 0;
        } else if (!c) n = LINE_SIZE;
        else if (n < LINE_SIZE) row[n++] = (char)c;
    }
    if (ferror(f)) rc = -EIO;
    fclose(f);
    return rc;
}

static int change(enum kind k, const char *system, const char *path, const char *emu)
{
    if (!valid_id(system) || (k != DEFAULT && !valid_rom(path)) ||
        (emu && k != FAVORITE && !valid_id(emu))) return -EINVAL;
    struct list *l = &lists[k];
    int index = find(k, system, path);
    if (index < 0 && !emu) return 0;
    if (index == 0 && emu && !strcmp(l->entry[0]->emulator, emu)) return 0;
    if (index < 0 && l->n == capacity[k]) {
        if (k != RECENT) return -ENOSPC;
        index = l->n - 1;
    }
    struct shelf_game *g = emu ? make_game(system, path, emu) : NULL;
    if (emu && !g) return -ENOMEM;
    struct list before = *l;
    if (index >= 0) {
        l->n--;
        memmove(l->entry + index, l->entry + index + 1, (l->n - index) * sizeof(*l->entry));
    }
    if (g) {
        memmove(l->entry + 1, l->entry, l->n * sizeof(*l->entry));
        l->entry[0] = g;
        l->n++;
    }
    int rc = save();
    if (rc) {
        *l = before;
        free(g);
    } else if (index >= 0) {
        free(before.entry[index]);
    }
    return rc;
}

int shelf_count(bool favorites) { return lists[favorites ? FAVORITE : RECENT].n; }

const struct shelf_game *shelf_get(bool favorites, int index)
{
    struct list *l = &lists[favorites ? FAVORITE : RECENT];
    return index >= 0 && index < l->n ? l->entry[index] : NULL;
}

bool shelf_favorite(const char *system, const char *path)
{
    return find(FAVORITE, system, path) >= 0;
}

int shelf_toggle(const char *system, const char *path)
{
    return change(FAVORITE, system, path, shelf_favorite(system, path) ? NULL : "");
}

int shelf_recent(const char *system, const char *path, const char *emulator)
{
    return emulator ? change(RECENT, system, path, emulator) : -EINVAL;
}

const char *shelf_default(const char *system)
{
    int idx = find(DEFAULT, system, "");
    return idx < 0 ? "" : lists[DEFAULT].entry[idx]->emulator;
}

int shelf_set_default(const char *system, const char *emulator)
{
    if (!emulator) return -EINVAL;
    return change(DEFAULT, system, "", *emulator ? emulator : NULL);
}
