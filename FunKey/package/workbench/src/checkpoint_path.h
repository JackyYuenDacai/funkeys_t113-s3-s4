#ifndef WB_CHECKPOINT_PATH_H
#define WB_CHECKPOINT_PATH_H

/* Shared by PicoArch and Startup. The ROM path includes its system directory
 * and extension, but never the PC simulator's mock SD root. */
#include "catalog.h"
#include "rom_scan.h"
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#else
#include <strings.h>
#endif

enum checkpoint_location {
    CHECKPOINT_PRIVATE, CHECKPOINT_LEGACY, CHECKPOINT_AMBIGUOUS, CHECKPOINT_EMPTY,
    CHECKPOINT_READ_ONLY
};

static size_t checkpoint_stem(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot ? (size_t)(dot - name) : strlen(name);
}

/* A basename-only state cannot identify which of two ROMs it belongs to.
 * Check all folders sharing this core, even for a Recent or Favorite launch.
 * An incomplete scan cannot establish ownership. */
static bool checkpoint_unique(const char *root, const char *core, const char *rom,
                              const char *name, size_t len)
{
    bool found = false;
    for (int i = 0; i < wb_system_count; ++i) {
        if (!wb_core_matches(i, core, NULL)) continue;
        char folder[256], path[ROM_PATH_MAX + 256];
        int n = snprintf(folder, sizeof(folder), "%s%s", root, wb_systems[i].dir);
        if (n < 0 || n >= (int)sizeof(folder)) return false;
        struct rom_list list = {0};
        int rc = rom_scan(&list, folder, i, wb_rom_matches);
        if (rc == -ENOENT) continue;
        bool ambiguous = rc || list.truncated;
        for (size_t j = 0; !ambiguous && j < list.count; ++j) {
            const char *leaf = strrchr(list.paths[j], '/');
            leaf = leaf ? leaf + 1 : list.paths[j];
            if (checkpoint_stem(leaf) != len || strncasecmp(name, leaf, len) ||
                !wb_core_matches(i, core, leaf)) continue;
            snprintf(path, sizeof(path), "%s/%s", wb_systems[i].dir, list.paths[j]);
            if (strcmp(path, rom)) ambiguous = true;
            else found = true;
        }
        rom_free(&list);
        if (ambiguous) return false;
    }
    return found;
}

/* dir ends in '/'. Return the full prefix before .stN. Always prefer a
 * previously created per-ROM directory, even after another ROM is removed.
 * Only legacy candidates pay for a library scan. Never write on a UI probe. */
static int checkpoint_prefix(char *out, size_t cap, const char *root, const char *dir,
                             const char *core, const char *rom, bool create)
{
    const char *name = strrchr(rom, '/');
    name = name ? name + 1 : rom;
    size_t len = checkpoint_stem(name);
    if (!len) return -1;
    /* FNV-1a over the complete path keeps a deep library within FAT filename
     * and save-backup depth limits. Keep the readable stem inside the folder. */
    uint64_t key = UINT64_C(14695981039346656037);
    for (const unsigned char *p = (const unsigned char *)rom; *p; ++p)
        key = (key ^ *p) * UINT64_C(1099511628211);
    char folder[1024];
    int n = snprintf(folder, sizeof(folder), "%srom-%016llx", dir, (unsigned long long)key);
    if (n < 0 || n >= (int)sizeof(folder)) return -1;
    int location = CHECKPOINT_PRIVATE;
    struct stat st;
#ifdef _WIN32
    if (!stat(folder, &st)) {
#else
    if (!lstat(folder, &st)) {
#endif
        if (!S_ISDIR(st.st_mode)) return -1;
    } else {
        if (errno != ENOENT) return -1;
        for (int slot = 99; slot >= 0; --slot) {
            n = snprintf(out, cap, "%s%.*s.st%d", dir, (int)len, name, slot);
            if (n < 0 || (size_t)n >= cap) return -1;
            if (stat(out, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0) continue;
            if (checkpoint_unique(root, core, rom, name, len)) {
                *strrchr(out, '.') = 0;
                return CHECKPOINT_LEGACY;
            }
            location = CHECKPOINT_AMBIGUOUS;
            break;
        }
        if (!create) return location == CHECKPOINT_AMBIGUOUS ? location : CHECKPOINT_EMPTY;
        /* A full or read-only card must still boot. Keep the private path
         * so a later write fails instead of replacing a shared slot. */
#ifdef _WIN32
        int rc = _mkdir(folder);
#else
        int rc = mkdir(folder, 0755);
#endif
        if (rc) {
            if (errno == EEXIST) return -1;
            location = CHECKPOINT_READ_ONLY;
        }
    }
    /* Leave space for PicoArch's atomic write and preview suffixes. */
    if (len > 220) {
        len = 220;
        while (len && ((unsigned char)name[len] & 0xc0) == 0x80) --len;
    }
    n = snprintf(out, cap, "%s/%.*s", folder, (int)len, name);
    return n < 0 || (size_t)n >= cap ? -1 : location;
}
#endif
