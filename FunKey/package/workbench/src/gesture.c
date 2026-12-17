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
    if (n == 3) {
        bool up = b[0].y < a[0].y;
        for (int i = 0; i < 3; i++) {
            int dy = b[i].y - a[i].y;
            if ((up ? -dy : dy) < 140 || abs(b[i].x - a[i].x) * 2 > abs(dy))
                return NONE;
        }
        return up ? SWIPE_UP : SWIPE_DOWN;
    }
    double delta = separation(b) - separation(a);
    double drift = hypot(b[0].x+b[1].x-a[0].x-a[1].x, b[0].y+b[1].y-a[0].y-a[1].y);
    if (fabs(delta) < 160 || drift > 1.25*fabs(delta)) return NONE;
    return delta > 0 ? PINCH_OUT : PINCH_IN;
}

enum gesture gesture_frame(struct trace *t, const struct point *p, int n, uint32_t now)
{
    if (t->peak && now - t->start > 1800) t->cancelled = true;
    if (!n) {
        enum gesture g = !t->cancelled && t->peak >= 2 ? t->result : NONE;
        *t = (struct trace){0};
        return g;
    }
    if (n > 3) t->cancelled = true;
    if (t->cancelled) return NONE;
    for (int i = 0; i < n; i++) {
        if (p[i].x < 0 || p[i].y < 0 || p[i].x > 1000 || p[i].y > 1000)
            t->cancelled = true;
    }
    if (n < t->peak) t->lifting = true;
    else if (t->lifting) t->cancelled = true;
    else if (n > t->peak) {
        if (!t->peak) t->start = now;
        memcpy(t->origin, p, n * sizeof(*p));
        t->peak = n;
        t->result = NONE;
    } else if (n >= 2) {
        for (int i = 0; i < n; i++)
            if (p[i].id != t->origin[i].id) t->cancelled = true;
        t->result = classify(t->origin, p, n);
    }
    return NONE;
}
