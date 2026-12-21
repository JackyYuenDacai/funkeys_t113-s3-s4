/* Linux gamepads shared by Startup and the T113 NDS input thread. */
#ifndef T113_GAMEPAD_H
#define T113_GAMEPAD_H
#include <linux/input.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/ioctl.h>

enum pad_button {
    PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_A, PAD_B, PAD_X, PAD_Y,
    PAD_L, PAD_R, PAD_L2, PAD_R2, PAD_START, PAD_SELECT, PAD_MENU, PAD_COUNT
};

static const unsigned pad_codes[PAD_COUNT] = {
    BTN_DPAD_UP, BTN_DPAD_DOWN, BTN_DPAD_LEFT, BTN_DPAD_RIGHT,
    BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_WEST, BTN_TL, BTN_TR,
    BTN_TL2, BTN_TR2, BTN_START, BTN_SELECT, BTN_MODE
};

struct gamepad {
    struct input_absinfo axis[2];
    unsigned keys, hat, stick;
    bool dropped;
};

static inline bool pad_probe(int fd, struct gamepad *pad)
{
    unsigned char keys[(KEY_CNT+7)/8] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) < 0 ||
        !(keys[BTN_SOUTH/8] & (1u << (BTN_SOUTH%8))) ||
        !(keys[BTN_EAST/8] & (1u << (BTN_EAST%8)))) return false;
    *pad = (struct gamepad){0};
    for (int i = 0; i < 2; i++)
        ioctl(fd, EVIOCGABS(ABS_X+i), &pad->axis[i]);
    return true;
}

static inline unsigned pad_held(const struct gamepad *pad)
{
    return pad->keys | pad->hat | pad->stick;
}

/* Power is a wake event, never a remappable or repeating pad button. */
static inline bool pad_power_pressed(const struct gamepad *pad, const struct input_event *ev)
{
    return !pad->dropped && ev->type == EV_KEY && ev->code == KEY_POWER && ev->value == 1;
}

/* Startup calibrates normalized values while the emulators retain the
 * original linear range. Use 64-bit intermediates for signed evdev axes. */
static inline int pad_normalize(const struct input_absinfo *a, int value)
{
    int64_t span = (int64_t)a->maximum - a->minimum;
    if (span <= 0) return 0;
    if (value <= a->minimum) return -1000;
    if (value >= a->maximum) return 1000;
    return (2 * (int64_t)value - a->maximum - a->minimum) * 1000 / span;
}

static inline void pad_stick(struct gamepad *pad, int vertical, int value)
{
    unsigned neg = 1u << (vertical ? PAD_UP : PAD_LEFT);
    unsigned pos = 1u << (vertical ? PAD_DOWN : PAD_RIGHT);
    int threshold = (pad->stick & (neg | pos)) ? 350 : 550;
    pad->stick = (pad->stick & ~(neg | pos)) |
        (value <= -threshold ? neg : value >= threshold ? pos : 0);
}

/* Aggregate the stick and digital pad so releasing one doesn't cancel
 * the other. Hysteresis avoids movement from stick noise near center. */
static inline void pad_event(struct gamepad *pad, const struct input_event *ev)
{
    if (ev->type == EV_SYN && ev->code == SYN_DROPPED) {
        pad->dropped = true;
        pad->keys = pad->hat = pad->stick = 0;
    }
    if (pad->dropped) {
        if (ev->type == EV_SYN && ev->code == SYN_REPORT) pad->dropped = false;
        return;
    }
    if (ev->type == EV_KEY && ev->value != 2) {
        for (int i = 0; i < PAD_COUNT; i++) {
            if (pad_codes[i] != ev->code) continue;
            if (ev->value) pad->keys |= 1u << i;
            else pad->keys &= ~(1u << i);
            break;
        }
    }
    if (ev->type != EV_ABS) return;
    bool hat = ev->code == ABS_HAT0X || ev->code == ABS_HAT0Y;
    if (!hat && ev->code != ABS_X && ev->code != ABS_Y) return;
    int vertical = ev->code == ABS_Y || ev->code == ABS_HAT0Y;
    if (!hat) {
        pad_stick(pad, vertical, pad_normalize(&pad->axis[vertical], ev->value));
    } else {
        unsigned neg = 1u << (vertical ? PAD_UP : PAD_LEFT);
        unsigned pos = 1u << (vertical ? PAD_DOWN : PAD_RIGHT);
        pad->hat = (pad->hat & ~(neg | pos)) |
            (ev->value < 0 ? neg : ev->value > 0 ? pos : 0);
    }
}
#endif
