#ifndef WB_CHECKPOINTS_H
#define WB_CHECKPOINTS_H
#include "checkpoint_path.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

struct checkpoint { int slot; time_t modified; };

/* Probe only numbered states, never battery RAM, preview images or backups. */
static int checkpoints(const char *root, const char *core, const char *rom,
                       struct checkpoint out[100], bool *ambiguous)
{
    if (!core || !rom || !root) return 0;
    const char *id = strrchr(core, '/');
    id = id ? id + 1 : core;
    const char *end = strstr(id, "_libretro.so");
    char key[128], dir[1024], prefix[1536], file[1552];
    if (!end || end == id || strcmp(end, "_libretro.so") || (size_t)(end-id) >= sizeof(key))
        return 0;
    snprintf(key, sizeof(key), "%.*s", (int)(end - id), id);
    struct stat st;
    int size = snprintf(dir, sizeof(dir), "%s/mnt/FunKey/.picoarch-%s/", root, key);
    if (size < 0 || size >= (int)sizeof(dir)) return 0;
    if (stat(dir, &st) || !S_ISDIR(st.st_mode)) {
        size = snprintf(dir, sizeof(dir), "%s/mnt/FunKey/.picoarch/data/%s/", root, key);
        if (size < 0 || size >= (int)sizeof(dir) || stat(dir, &st) || !S_ISDIR(st.st_mode))
            return 0;
    }
    int mode = checkpoint_prefix(prefix, sizeof(prefix), root, dir, key, rom, false);
    *ambiguous = mode == CHECKPOINT_AMBIGUOUS;
    if (mode < 0 || mode == CHECKPOINT_EMPTY || *ambiguous) return 0;
    int count = 0;
    for (int slot = 99; slot >= 0; slot--) {
        size = snprintf(file, sizeof(file), "%s.st%d", prefix, slot);
        if (size < 0 || size >= (int)sizeof(file) || stat(file, &st) ||
            !S_ISREG(st.st_mode) || st.st_size <= 0) continue;
        int i = count++;
        while (i && out[i-1].slot != 99 && st.st_mtime > out[i-1].modified) {
            out[i] = out[i-1];
            i--;
        }
        out[i] = (struct checkpoint){slot, st.st_mtime};
    }
    return count;
}
#endif
