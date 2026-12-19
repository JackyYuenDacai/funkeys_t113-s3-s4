#ifndef T113_MUSIC_H
#define T113_MUSIC_H
#include <stdbool.h>

enum playback { STOPPED, PLAYING, PAUSED, FINISHED, PLAY_FAILED };
bool music_start(const char *path);
void music_stop(void);
void music_toggle(void);
enum playback music_poll(void);
#endif
