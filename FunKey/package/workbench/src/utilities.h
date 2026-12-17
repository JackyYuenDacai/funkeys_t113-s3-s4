#ifndef WB_UTILITIES_H
#define WB_UTILITIES_H
#include "wb.h"
#include <stdint.h>

enum utility { SAVE_BACKUP, FILES, ROM_SCAN, STORAGE, GALLERY, PLAY_TIMER, BOOT_MODE, DIAGNOSTICS };
extern const char *const utility_names[8];
void utility_open(enum utility item);
void utility_close(void);
void utility_view(struct view *v);
bool utility_key(enum key k);
void utility_tap(int row);
bool utility_tick(void);
void utility_played(uint32_t seconds);
#endif
