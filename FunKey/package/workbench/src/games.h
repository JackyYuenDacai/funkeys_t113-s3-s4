#ifndef WB_GAMES_H
#define WB_GAMES_H

#include "catalog.h"
#include "wb.h"

enum game_action { GAME_STAY, GAME_HOME, GAME_CLASSIC };

void games_enter(void);
void games_open_recent(void);
void games_last_title(char *dest, size_t size);
void games_leave(void);
void games_view(struct view *view);
enum game_action games_key(enum key key);
enum game_action games_tap(int item);
bool games_keyboard(void);
bool games_pending(void);
bool games_run(void);
const char *games_key_name(int index);

/* Only the Linux adapter can execute a game. The PC adapter uses samples. */
enum { WB_PLAY_HOME = 1 };
int wb_play(const struct wb_emulator *emu, const char *rom, char *error, size_t size);
const char *wb_library_directory(void);

#endif
