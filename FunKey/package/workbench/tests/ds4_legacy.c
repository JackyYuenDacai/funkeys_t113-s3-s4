/* No input nodes or virtual terminals are touched. */
#undef NDEBUG
#include <assert.h>
#include "ds4_legacy.h"

static void routing(void)
{
    assert(ds4_legacy_id(BUS_USB, 0x054c, 0x05c4, "T113Boy Wireless Controller"));
    assert(ds4_legacy_id(BUS_BLUETOOTH, 0x054c, 0x09cc, NULL));
    assert(ds4_legacy_id(BUS_USB, 0x054c, 0x0ba0, NULL));
    assert(!ds4_legacy_id(BUS_VIRTUAL, 0x054c, 0x09cc, NULL));
    assert(!ds4_legacy_id(BUS_USB, 0x054c, 0x0ce6, NULL));
    assert(!ds4_legacy_id(BUS_BLUETOOTH, 0x9797, 0x05c4, NULL));
    assert(ds4_legacy_id(BUS_BLUETOOTH, 0, 0, "Pocket 74 DS4"));
    assert(!ds4_legacy_id(BUS_BLUETOOTH, 0, 0, "Pocket 74 DS4 Touchpad"));
    assert(!ds4_legacy_id(BUS_USB, 0, 0, "Pocket 74 DS4"));
    assert(ds4_legacy_game("/usr/games/gpsp", 'S'));
    assert(ds4_legacy_game("/usr/games/PicoDrive", 'R'));
    assert(!ds4_legacy_game("/usr/games/gpsp", 'T')); /* In-game overlay */
    assert(!ds4_legacy_game("/usr/games/gpsp (deleted)", 'R'));
    assert(!ds4_legacy_game("/mnt/gpsp", 'S'));
    assert(!ds4_legacy_game("/bin/sh", 'R'));
    assert(!ds4_legacy_game("/usr/bin/funkey-workbench", 'R'));
    assert(!ds4_legacy_game("/usr/games/picoarch", 'R'));
    assert(!ds4_legacy_game("/usr/games/drastic/drastic", 'R'));
    assert(!ds4_legacy_game("/usr/games/miyoo64", 'R'));
    assert(!ds4_legacy_game("/usr/lib/miyoo64/ld-linux-armhf.so.3", 'S'));
}

static void keys(void)
{
    const unsigned short expected[] = {
        KEY_U, KEY_D, KEY_L, KEY_R, KEY_B, KEY_A, KEY_X, KEY_Y,
        KEY_M, KEY_N, KEY_V, KEY_O, KEY_S, KEY_K, KEY_Q
    };
    struct input_event out[PAD_COUNT+1];
    assert(sizeof(expected) == sizeof(ds4_legacy_keys));
    assert(ds4_legacy_changes(0, 0, out) == 0);
    unsigned all = (1u << PAD_COUNT) - 1;
    assert(ds4_legacy_changes(0, all, out) == PAD_COUNT+1);
    for (unsigned i = 0; i < PAD_COUNT; ++i)
        assert(out[i].type == EV_KEY && out[i].code == expected[i] && out[i].value == 1);
    assert(out[PAD_COUNT].type == EV_SYN && out[PAD_COUNT].code == SYN_REPORT);
    assert(!ds4_legacy_changes(all, all, out));
    assert(ds4_legacy_changes(all, 0, out) == PAD_COUNT+1);
    for (unsigned i = 0; i < PAD_COUNT; ++i)
        assert(out[i].type == EV_KEY && out[i].code == expected[i] && out[i].value == 0);
}

static void report(void)
{
    struct gamepad pad = {0};
    pad.axis[0].maximum = 255;
    struct input_event out[PAD_COUNT+1];
    pad_event(&pad, &(struct input_event){.type=EV_ABS, .code=ABS_HAT0X, .value=-1});
    unsigned held = pad_held(&pad);
    assert(ds4_legacy_changes(0, held, out) == 2 && out[0].code == KEY_L);
    pad_event(&pad, &(struct input_event){.type=EV_ABS, .code=ABS_X, .value=0});
    pad_event(&pad, &(struct input_event){.type=EV_ABS, .code=ABS_HAT0X, .value=0});
    assert(!ds4_legacy_changes(held, pad_held(&pad), out));
    pad_event(&pad, &(struct input_event){.type=EV_KEY, .code=BTN_SOUTH, .value=1});
    assert(ds4_legacy_changes(held, pad_held(&pad), out) == 2 && out[0].code == KEY_B);
    held = pad_held(&pad);
    pad_event(&pad, &(struct input_event){.type=EV_SYN, .code=SYN_DROPPED});
    assert(ds4_legacy_changes(held, pad_held(&pad), out) == 3);
    assert(!out[0].value && !out[1].value && out[2].type == EV_SYN);
}

int main(void)
{
    routing();
    keys();
    report();
    return 0;
}
