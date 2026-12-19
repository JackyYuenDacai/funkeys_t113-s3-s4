#ifndef WB_MOTION_H
#define WB_MOTION_H
#include "lvgl.h"
#include "wb.h"

void motion_input(void);
void motion_pause(void);
int motion_wait(uint32_t now,int limit);
bool motion_step(uint32_t now,int battery,bool playing,enum page page,lv_area_t *dirty);
void motion_draw(lv_draw_ctx_t *ctx,const uint8_t *mask);
#endif
