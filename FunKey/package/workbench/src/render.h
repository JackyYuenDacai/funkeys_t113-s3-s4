#ifndef WB_RENDER_H
#define WB_RENDER_H

#include "wb.h"
#include "lvgl.h"

struct damage;
void render_canvas(lv_color_t *canvas, void (*show)(const struct damage *));

void render_animate(uint32_t now);
void render_init(bool touch);
void render_free(void);
int render_tile_at(int x, int y);
int render_row_at(int x, int y);
int render_game_item(int x, int y, bool keyboard);
int render_key_at(int x, int y);
void render_view(enum page page, const struct view *v, int battery);

#endif
