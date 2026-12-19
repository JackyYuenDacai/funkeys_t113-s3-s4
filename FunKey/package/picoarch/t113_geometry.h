#ifndef T113_GEOMETRY_H
#define T113_GEOMETRY_H
#include <stdbool.h>
#include <stdint.h>

struct t113_view {
    unsigned w, h, x, y;
};

/* Keep the source pixels untouched. Pad one axis of the input rectangle
 * so that scaling that rectangle to the LCD preserves the game's aspect.
 * Round the crop to an even number of pixels for the display engine. */
static bool t113_viewport(unsigned w, unsigned h, unsigned ax, unsigned ay,
                          struct t113_view *v)
{
    if (w < 8 || h < 8 || w > SCREEN_WIDTH || h > SCREEN_HEIGHT ||
        !ax || !ay || ax > 65535 || ay > 65535)
        return false;

    uint64_t wide = (uint64_t)ax * SCREEN_HEIGHT;
    uint64_t tall = (uint64_t)ay * SCREEN_WIDTH;
    uint64_t cw = w, ch = h;
    if (wide > tall)
        ch = (h * wide + tall) / (2 * tall) * 2;
    else
        cw = (w * tall + wide) / (2 * wide) * 2;
    cw = (cw + 1) & ~1ULL;
    ch = (ch + 1) & ~1ULL;
    if (cw < w || ch < h || cw > SCREEN_WIDTH || ch > SCREEN_HEIGHT)
        return false;
    *v = (struct t113_view){cw, ch, (cw - w) / 2, (ch - h) / 2};
    return true;
}
#endif
