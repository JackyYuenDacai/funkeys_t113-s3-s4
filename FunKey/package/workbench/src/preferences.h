#ifndef T113_PREFERENCES_H
#define T113_PREFERENCES_H
#include "wb.h"
#include "controls.h"
extern struct controls preferences;
void preferences_load(void);
int preference_rows(enum page page);
void preference_view(struct view *v, enum page page, int row);
int preference_change(enum page page, int row, int direction);
#endif
