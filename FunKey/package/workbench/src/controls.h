#ifndef T113_CONTROLS_H
#define T113_CONTROLS_H
#include <stdbool.h>

enum gesture { SWIPE_UP, SWIPE_DOWN, PINCH_IN, PINCH_OUT,
               TWO_UP, TWO_DOWN, TWO_LEFT, TWO_RIGHT, TWO_TAP,
               THREE_LEFT, THREE_RIGHT, THREE_TAP, TWO_HOLD, THREE_HOLD, GESTURES, NONE = -1 };
enum action { DISABLED, SYSTEM_MENU, LOUDER, QUIETER, BRIGHTER, DIMMER, MUTE_TOGGLE,
              FULL_LIGHT, LOW_LIGHT, SCREENSHOT, TO_STARTUP, OPEN_POWER, OPEN_SETTINGS, ACTIONS };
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
