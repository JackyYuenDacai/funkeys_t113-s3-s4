#ifndef T113_PANEL_H
#define T113_PANEL_H
#include <stdbool.h>
#include <stdint.h>

enum { WIDTH = 540, HEIGHT = 620, BAR = 80, KEY_TOP = 380 };
enum action {
    KEYBOARD, TAP, SCROLL, TYPE, MOVE, SELECT_KEY, BACK_KEY, QUIT_KEY
};
struct action_event { enum action action; int x, y, origin; };

bool panel_init(void);
bool panel_next(int timeout, struct action_event *event);
void panel_show(uint16_t pixels[HEIGHT][WIDTH]);
#endif
