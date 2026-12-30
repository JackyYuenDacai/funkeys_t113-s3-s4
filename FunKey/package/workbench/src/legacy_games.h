#ifndef T113_LEGACY_GAMES_H
#define T113_LEGACY_GAMES_H

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#ifndef T113_MENU_MARKERS
#define T113_MENU_MARKERS "/usr/share/t113boy/menus"
#endif

/* Keep the launcher's menu dispatch and the controller bridge in sync. */
static inline bool legacy_game_exe(const char *exe)
{
    static const char *const programs[] = {
        "/usr/games/gpsp", "/usr/games/sdlgnuboy", "/usr/games/gnuboy",
        "/usr/games/fceux", "/usr/games/psnes", "/usr/games/pcsx",
        "/usr/games/PicoDrive", "/usr/games/mednafen", "/usr/games/sdlretro"
    };
    for (size_t i = 0; i < sizeof(programs)/sizeof(*programs); ++i)
        if (!strcmp(exe, programs[i])) return true;
    return false;
}

/* Old binaries still open their own menu on Q. Only a rebuilt package
 * with its matching marker may receive this key. SDLRetro owns its pad. */
static inline bool legacy_menu_installed(const char *exe)
{
    if (!legacy_game_exe(exe) || !strcmp(exe, "/usr/games/sdlretro")) return false;
    char path[128];
    int n = snprintf(path, sizeof(path), "%s%s", T113_MENU_MARKERS, strrchr(exe, '/'));
    struct stat st;
    return n > 0 && n < (int)sizeof(path) && !lstat(path, &st) && S_ISREG(st.st_mode);
}
#endif
