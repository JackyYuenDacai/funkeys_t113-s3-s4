#ifndef T113_GESTURE_H
#define T113_GESTURE_H
#include "controls.h"
#include <stdint.h>
struct point { int id, x, y; };
struct trace {
    uint32_t start;
    int peak;
    struct point origin[3];
    bool cancelled, lifting, moved;
    uint32_t together, released;
    enum gesture result;
};
/* Feed one frame at a time, in slot order, coordinates normalized to 0..1000. */
enum gesture gesture_frame(struct trace *t, const struct point *p, int n, uint32_t now);
#endif
