#ifndef WB_SKINS_H
#define WB_SKINS_H
#include "lvgl.h"

#include "theme.h"
void skin_backdrop(lv_draw_ctx_t *ctx, enum skin skin, const uint16_t *image, bool preview);
bool atlas_label(lv_draw_ctx_t *ctx,int x,int cy,int width,const char *s,
                 unsigned ink,lv_text_align_t align,int height);
bool pixel_label(lv_draw_ctx_t *ctx, int x, int cy, int width, const char *s,
                 unsigned ink, lv_text_align_t align, int scale);
#endif
