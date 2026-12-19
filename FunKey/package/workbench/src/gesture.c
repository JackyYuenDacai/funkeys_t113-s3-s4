#include "gesture.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

static double separation(const struct point *p)
{
    return hypot(p[0].x - p[1].x, p[0].y - p[1].y);
}

static enum gesture classify(const struct point *a, const struct point *b, int n)
{
    if (n == 2) {
        double delta = separation(b) - separation(a);
        double drift = hypot(b[0].x+b[1].x-a[0].x-a[1].x, b[0].y+b[1].y-a[0].y-a[1].y);
        if (fabs(delta) >= 160 && drift <= 1.25*fabs(delta))
            return delta > 0 ? PINCH_OUT : PINCH_IN;
    }
    int x = b[0].x - a[0].x, y = b[0].y - a[0].y;
    bool horizontal = abs(x) > abs(y);
    bool negative = (horizontal ? x : y) < 0;
    for (int i = 0; i < n; i++) {
        int dx = b[i].x - a[i].x, dy = b[i].y - a[i].y;
        int along = horizontal ? dx : dy, across = horizontal ? dy : dx;
        if ((negative ? -along : along) < 140 || abs(across)*2 > abs(along))
            return NONE;
    }
    if (n == 2) return horizontal ? (negative ? TWO_LEFT : TWO_RIGHT) :
                                   (negative ? TWO_UP : TWO_DOWN);
    return horizontal ? (negative ? THREE_LEFT : THREE_RIGHT) :
                        (negative ? SWIPE_UP : SWIPE_DOWN);
}

enum gesture gesture_frame(struct trace *t, const struct point *p, int n, uint32_t now)
{
    if (t->peak && now - t->start > 1800) t->cancelled = true;
    if (!n) {
        enum gesture g = !t->cancelled && t->peak >= 2 ? t->result : NONE;
        if (!t->cancelled && t->peak >= 2 && !t->moved && t->together - t->start <= 180) {
            uint32_t ms = (t->lifting ? t->released : now) - t->together;
            if (ms >= 35 && ms <= 280) g = t->peak == 2 ? TWO_TAP : THREE_TAP;
            else if (ms >= 650) g = t->peak == 2 ? TWO_HOLD : THREE_HOLD;
        }
        *t = (struct trace){0};
        return g;
    }
    if (n > 3) t->cancelled = true;
    if (t->cancelled) return NONE;
    for (int i = 0; i < n; i++) {
        if (p[i].x < 0 || p[i].y < 0 || p[i].x > 1000 || p[i].y > 1000)
            t->cancelled = true;
    }
    if (n < t->peak) {
        if (!t->lifting) t->released = now;
        t->lifting = true;
    }
    else if (t->lifting) t->cancelled = true;
    else if (n > t->peak) {
        if (!t->peak) t->start = now;
        memcpy(t->origin, p, n * sizeof(*p));
        t->peak = n;
        t->together = now;
        t->result = NONE;
    } else if (n >= 2) {
        for (int i = 0; i < n; i++) {
            if (p[i].id != t->origin[i].id) t->cancelled = true;
            if (abs(p[i].x-t->origin[i].x)>35 || abs(p[i].y-t->origin[i].y)>35)
                t->moved = true;
        }
        t->result = classify(t->origin, p, n);
    }
    return NONE;
}
