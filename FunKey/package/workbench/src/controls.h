#ifndef T113_CONTROLS_H
#define T113_CONTROLS_H
#include <stdbool.h>

enum gesture { SWIPE_UP, SWIPE_DOWN, PINCH_IN, PINCH_OUT, GESTURES, NONE = -1 };
enum action { DISABLED, SYSTEM_MENU, LOUDER, QUIETER, BRIGHTER, DIMMER, ACTIONS };
enum tone { SILENT, TICK, POP, CHIME, TONES };

struct controls {
    int enabled, binding[GESTURES];
    int move, open, level; /* level in 20% steps */
};
#define DEFAULT_CONTROLS ((struct controls){1, {SYSTEM_MENU, SYSTEM_MENU, QUIETER, LOUDER}, TICK, CHIME, 3})
int controls_load(struct controls *c);
int controls_save(const struct controls *c);
int adjust_control(enum action action);
int picture_level(void);
void sound_play(int tone, int level);
void sound_stop(void);

#endif
