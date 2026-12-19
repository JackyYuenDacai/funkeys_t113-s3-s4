#ifndef WB_SAVE_MANAGER_H
#define WB_SAVE_MANAGER_H

#include "wb.h"

void save_manager_open(void);
void save_manager_close(void);
bool save_manager_tick(void);
bool save_manager_key(enum key k);
void save_manager_tap(int row);
void save_manager_view(struct view *v);

#endif
