#ifndef WB_RECORDER_H
#define WB_RECORDER_H

#include "wb.h"

void recorder_enter(void);
void recorder_leave(void);
bool recorder_key(enum key key); /* True returns to Toolbox. */
bool recorder_tap(int row);
bool recorder_tick(uint32_t now_ms);
bool recorder_busy(void);
void recorder_view(struct view *v);

#endif
