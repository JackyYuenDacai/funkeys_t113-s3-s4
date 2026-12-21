#undef NDEBUG
#include <assert.h>
#include "gamepad.h"

static struct gamepad pad;

static void check(int type, int code, int value, unsigned expected)
{
    struct input_event ev = {.type = type, .code = code, .value = value};
    pad_event(&pad, &ev);
    assert(pad_held(&pad) == expected);
}

int main(void)
{
    pad.axis[0].maximum = 255;
    pad.axis[1].minimum = -32768;
    pad.axis[1].maximum = 32767;
    assert(pad_normalize(&pad.axis[0], -1) == -1000);
    assert(pad_normalize(&pad.axis[0], 320) == 1000);
    assert(pad_normalize(&pad.axis[1], 0) == 0);
    struct input_absinfo invalid = {0};
    assert(pad_normalize(&invalid, 1) == 0);
    unsigned left = 1u << PAD_LEFT, right = 1u << PAD_RIGHT;
    pad_stick(&pad, 0, -549);
    assert(!pad_held(&pad));
    pad_stick(&pad, 0, -550);
    assert(pad_held(&pad) == left);
    pad_stick(&pad, 0, -350);
    assert(pad_held(&pad) == left);
    pad_stick(&pad, 0, -349);
    assert(!pad_held(&pad));
    check(EV_ABS, ABS_X, 130, 0);
    check(EV_ABS, ABS_HAT0X, 1, right);
    check(EV_ABS, ABS_HAT0X, 0, 0);
    check(EV_ABS, ABS_HAT0X, -1, left);
    check(EV_ABS, ABS_X, 0, left);
    check(EV_ABS, ABS_HAT0X, 0, left);
    check(EV_ABS, ABS_X, 68, left);
    check(EV_ABS, ABS_X, 95, 0);
    check(EV_ABS, ABS_X, 68, 0);
    check(EV_ABS, ABS_X, 255, right);
    check(EV_ABS, ABS_Y, -30000, right | (1u << PAD_UP));
    check(EV_ABS, ABS_X, 128, 1u << PAD_UP);
    check(EV_ABS, ABS_Y, 32000, 1u << PAD_DOWN);
    check(EV_ABS, ABS_Y, 0, 0);
    check(EV_KEY, BTN_SOUTH, 1, 1u << PAD_A);
    check(EV_KEY, BTN_EAST, 1, (1u << PAD_A) | (1u << PAD_B));
    check(EV_KEY, BTN_SOUTH, 0, 1u << PAD_B);
    struct input_event power = {.type = EV_KEY, .code = KEY_POWER, .value = 1};
    assert(pad_power_pressed(&pad, &power));
    check(EV_KEY, KEY_POWER, 1, 1u << PAD_B);
    power.value = 2;
    assert(!pad_power_pressed(&pad, &power));
    power.value = 0;
    assert(!pad_power_pressed(&pad, &power));
    check(EV_SYN, SYN_DROPPED, 0, 0);
    power.value = 1;
    assert(!pad_power_pressed(&pad, &power));
    check(EV_KEY, BTN_START, 1, 0);
    check(EV_SYN, SYN_REPORT, 0, 0);
    check(EV_KEY, BTN_MODE, 1, 1u << PAD_MENU);
    check(EV_KEY, BTN_MODE, 0, 0);
    check(EV_KEY, BTN_DPAD_LEFT, 1, left);
    check(EV_KEY, BTN_DPAD_LEFT, 0, 0);
    return 0;
}
