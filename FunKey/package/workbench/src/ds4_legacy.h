#ifndef T113_DS4_LEGACY_H
#define T113_DS4_LEGACY_H

#include "gamepad.h"
#include "legacy_games.h"
#include <stddef.h>
#include <string.h>

/* Stopped games belong to the overlay. */
static inline bool ds4_legacy_game(const char *exe, char state)
{
    return (state == 'R' || state == 'S') && legacy_game_exe(exe);
}

/* Combine both Menu buttons into one press. Never translate other onboard
 * controls, or game buttons from a controller that we haven't grabbed. */
static inline bool ds4_legacy_route(unsigned pad, unsigned onboard, bool grabbed,
                                    bool hooked, unsigned *keys)
{
    const unsigned menu = 1u << PAD_MENU;
    if ((pad | onboard) & menu) {
        *keys = hooked ? menu : 0;
        return !hooked; /* Hand off immediately to the supervised overlay. */
    }
    *keys = grabbed ? pad : 0;
    return false;
}

#define DS4_LEGACY_BT_NAME "Pocket 74 DS4"

static inline bool ds4_legacy_id(unsigned bus, unsigned vendor, unsigned product, const char *name)
{
    if (bus != BUS_USB && bus != BUS_BLUETOOTH) return false;
    if (vendor == 0x054c &&
        (product == 0x05c4 || product == 0x09cc || product == 0x0ba0)) return true;
    return bus == BUS_BLUETOOTH && name && !strcmp(name, DS4_LEGACY_BT_NAME);
}

/* Match PicoArch's in-game layout. The south button is B in these games. */
static const unsigned short ds4_legacy_keys[PAD_COUNT] = {
    [PAD_UP] = KEY_U, [PAD_DOWN] = KEY_D, [PAD_LEFT] = KEY_L, [PAD_RIGHT] = KEY_R,
    [PAD_A] = KEY_B, [PAD_B] = KEY_A, [PAD_X] = KEY_X, [PAD_Y] = KEY_Y,
    [PAD_L] = KEY_M, [PAD_R] = KEY_N, [PAD_L2] = KEY_V, [PAD_R2] = KEY_O,
    [PAD_START] = KEY_S, [PAD_SELECT] = KEY_K, [PAD_MENU] = KEY_Q
};

/* Aggregate hat + stick changes at SYN_REPORT. Preserve fast taps when
 * several reports are returned in one read, and neutralize on lost sync. */
static inline size_t ds4_legacy_changes(unsigned before, unsigned after,
                                        struct input_event out[PAD_COUNT + 1])
{
    size_t n = 0;
    for (unsigned i = 0; i < PAD_COUNT; ++i) {
        if (!((before ^ after) & (1u << i))) continue;
        out[n++] = (struct input_event){.type = EV_KEY, .code = ds4_legacy_keys[i],
                                        .value = !!(after & (1u << i))};
    }
    if (n) out[n++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
    return n;
}
#endif
