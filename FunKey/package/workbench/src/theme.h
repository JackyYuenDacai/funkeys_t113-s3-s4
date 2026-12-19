#ifndef WB_THEME_H
#define WB_THEME_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum icon {
    MOON, RELOAD, SHUTDOWN, SUN, PLAY, MINUS, PLUS, HOME, SLIDERS, MENU,
    CHIP, PAD, GRID, DOCUMENT, PINS, SCOPE, CONSOLE, SCREEN, INFO, COLORS,
    FOLDER, SAVE, FIND, CARD, PHOTO, TIME, PULSE, USB, RADIO, BT, CELL,
    SOUND, HAND, OK, CROSS, BACK, STAR, LAYERS, ALERT, UP, DOWN, IN, OUT,
    TOOLBOX, NOTE, PAUSE, PREVIOUS, NEXT, PARTICLES, FONT_SHEET, ICON_COUNT
};
struct icon_image { unsigned char *rgba; unsigned size; };
/* Rules and a square RGBA sprite atlas travel with the theme. */
struct animation {
    int x, y, width, height, grid, size, count, trail, fps, panel_opacity;
    char dx[192], dy[192], opacity[192], change[192];
};
enum skin { WAVE, ARCADE, POCKET, FLAT };
struct palette {
    unsigned bg, tile, fg, dim, focus, blue, orange, violet, gold, red, edge, shadow;
};
extern const struct palette palettes[3];
struct theme {
    enum skin style, backdrop;
    bool pixel, atlas;
    struct animation animation;
    struct palette colors;
    char name[48], wallpaper[256];
};
uint16_t *skin_snapshot(enum skin style);
void theme_builtin(struct theme *t, int index);
#ifndef WB_PC
bool theme_parse(struct theme *t,const char *data,size_t len);
char *theme_encode(const struct theme *t);
bool wallpaper_name(const char *name);
#endif
#endif
