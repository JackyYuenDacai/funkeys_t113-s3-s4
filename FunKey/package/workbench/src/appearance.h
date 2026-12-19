#ifndef T113_APPEARANCE_H
#define T113_APPEARANCE_H
#include "wb.h"
#include "theme.h"
enum { THEME_COUNT=3, WALLPAPER_ROW=3, EXPORT_ROW, RELOAD_ROW, WALL_PREV, WALL_NEXT,
       THEME_PREV, THEME_NEXT, MOTION_ROW, WALL_W=1080, WALL_H=1240 };
bool appearance_motion(void);
void appearance_init(void);
uint16_t *decode_picture(unsigned char *data, size_t len, int *width, int *height);
void appearance_reload(void);
void appearance_open(void);
void appearance_leave(void);
void appearance_free(void);
int appearance_theme(void);
const struct theme *appearance_active(void);
const struct icon_image *appearance_icon(enum icon id);
const struct theme *appearance_option(int row);
const uint16_t *appearance_wallpaper(void);
void appearance_view(struct view *v);
void appearance_change(int row, int direction);
int appearance_move(int row,int direction);
#endif
