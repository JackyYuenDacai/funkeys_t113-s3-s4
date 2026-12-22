#ifndef WB_INSTRUMENTS_H
#define WB_INSTRUMENTS_H

#include "wb.h"

/* The foreground dashboard and plotter share one passive port and history. */
void instruments_enter(bool plotter);
void instruments_leave(void);
bool instruments_key(enum key key); /* true returns to Toolbox */
bool instruments_tap(int row);
bool instruments_tick(uint32_t now_ms);
bool instruments_busy(void);
void instruments_view(struct view *v);

#endif
