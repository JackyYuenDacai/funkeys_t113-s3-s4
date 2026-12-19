#ifndef WB_CHECKPOINTS_H
#define WB_CHECKPOINTS_H
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

struct checkpoint { int slot; time_t modified; };

/* PicoArch names states after the basename without its final extension.
 * Probe only numbered states, never battery RAM, preview images or backups. */
static int checkpoints(const char *home, const char *core, const char *rom,
                       struct checkpoint out[100])
{
    if (!core || !rom || !home) return 0;
    const char *name = strrchr(rom, '/');
    name = name ? name + 1 : rom;
    const char *dot = strrchr(name, '.');
    int len = dot ? (int)(dot - name) : (int)strlen(name);
    const char *id = strrchr(core, '/');
    id = id ? id + 1 : core;
    const char *end = strstr(id, "_libretro.so");
    if (!end || end == id || strcmp(end, "_libretro.so") || len < 1) return 0;
    int n = (int)(end - id);
    char dir[1024], file[1536];
    struct stat st;
    int size = snprintf(dir, sizeof(dir), "%s/.picoarch-%.*s", home, n, id);
    if (size < 0 || size >= (int)sizeof(dir)) return 0;
    if (stat(dir, &st) || !S_ISDIR(st.st_mode)) {
        size = snprintf(dir, sizeof(dir), "%s/.picoarch/data/%.*s", home, n, id);
        if (size < 0 || size >= (int)sizeof(dir) || stat(dir, &st) || !S_ISDIR(st.st_mode))
            return 0;
    }
    int count = 0;
    for (int slot = 99; slot >= 0; slot--) {
        size = snprintf(file, sizeof(file), "%s/%.*s.st%d", dir, len, name, slot);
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
