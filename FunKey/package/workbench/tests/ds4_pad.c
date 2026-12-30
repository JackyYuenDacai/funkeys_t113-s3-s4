/* No real input devices, radio or motors: exercise the effect lifecycle and
 * address-specific power_supply lookup against a temporary directory. */
#define _POSIX_C_SOURCE 200809L
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdarg.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "gamepad.h"

#define DS4_SUPPLIES "."
#define ADDRESS "58:10:31:46:0E:A8"
#define PAD "sony_controller_battery_58:10:31:46:0e:a8"
#define OTHER "sony_controller_battery_01:02:03:04:05:06"

static int uploaded, started, released, waited;
static bool fail_start, ff_available;

static int fake_ioctl(int fd, unsigned long op, ...)
{
    assert(fd == 4);
    va_list args;
    va_start(args, op);
    if (op == EVIOCGBIT(EV_FF, (FF_CNT+7)/8)) {
        unsigned char *ff = va_arg(args, unsigned char *);
        if (ff_available) ff[FF_RUMBLE/8] |= 1u << (FF_RUMBLE%8);
    } else if (op == EVIOCSFF) {
        struct ff_effect *e = va_arg(args, struct ff_effect *);
        assert(e->id == -1 && e->type == FF_RUMBLE && !e->replay.delay);
        assert(e->replay.length == 200 && e->u.rumble.strong_magnitude);
        e->id = 9;
        ++uploaded;
    } else {
        assert(op == EVIOCRMFF && va_arg(args, int) == 9);
        ++released;
    }
    va_end(args);
    return 0;
}

static ssize_t fake_write(int fd, const void *buf, size_t n)
{
    const struct input_event *play = buf;
    assert(fd == 4 && n == sizeof(*play) && play->type == EV_FF);
    assert(play->code == 9 && play->value == 1);
    if (fail_start) { errno = ENODEV; return -1; }
    ++started;
    return n;
}

static int fake_sleep(const struct timespec *duration, struct timespec *left)
{
    (void)left;
    assert(duration->tv_sec == 0 && duration->tv_nsec == 220000000);
    ++waited;
    return 0;
}

#define ioctl fake_ioctl
#define write fake_write
#define nanosleep fake_sleep
#define main ds4_program
#include "../src/ds4_pad.c"
#undef main
#undef nanosleep
#undef write
#undef ioctl

static void put(const char *path, const char *text)
{
    FILE *file = fopen(path, "w");
    assert(file && fprintf(file, "%s\n", text) > 0 && !fclose(file));
}

int main(void)
{
    struct input_id id = {.bustype = BUS_BLUETOOTH, .vendor = 0x054c, .product = 0x09cc};
    assert(ds4_identity(id, "Wireless Controller"));
    id.product = 0;
    assert(!ds4_identity(id, "Wireless Controller"));
    assert(ds4_identity(id, "Pocket 74 DS4"));
    id.bustype = BUS_USB;
    assert(!ds4_identity(id, "Pocket 74 DS4"));
    id.product = 0x05c4;
    assert(ds4_identity(id, "Sony"));
    id.product = 0x0ba0;
    assert(ds4_identity(id, "Sony"));
    id.bustype = BUS_I2C;
    assert(!ds4_identity(id, "Sony"));

    assert(!has_rumble(4) && !uploaded && !started);
    ff_available = true;
    assert(has_rumble(4) && !pulse(4));
    assert(uploaded == 1 && started == 1 && waited == 1 && released == 1);
    fail_start = true;
    assert(pulse(4) == -1 && errno == ENODEV);
    assert(uploaded == 2 && started == 1 && waited == 1 && released == 2);

    assert(ds4_supply_matches(PAD "_2", ADDRESS));
    assert(!ds4_supply_matches(PAD "_2x", ADDRESS));
    assert(!ds4_supply_matches(PAD "9", ADDRESS));
    assert(ds4_supply_matches("ps-controller-battery-" ADDRESS, ADDRESS));
    assert(ds4_supply_matches("hid-" ADDRESS "-battery", ADDRESS));
    assert(!ds4_supply_matches("hid-" ADDRESS "-battery2", ADDRESS));

    char tmp[] = "/tmp/ds4-pad-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp));
    assert(!mkdir(OTHER, 0700) && !mkdir(PAD, 0700));
    put(OTHER "/type", "Battery");
    put(OTHER "/capacity", "97");
    assert(ds4_pad_battery(ADDRESS) == -1 && ds4_pad_battery("bad") == -1);
    put(PAD "/type", "Battery");
    put(PAD "/capacity", "0");
    assert(ds4_pad_battery(ADDRESS) == 0);
    put(PAD "/capacity", "101");
    assert(ds4_pad_battery(ADDRESS) == -1);
    put(PAD "/capacity", "7x");
    assert(ds4_pad_battery(ADDRESS) == -1);
    put(PAD "/capacity", "56");
    put(PAD "/present", "0");
    assert(ds4_pad_battery(ADDRESS) == -1);
    put(PAD "/present", "1");
    put(PAD "/scope", "System");
    assert(ds4_pad_battery(ADDRESS) == -1);
    put(PAD "/scope", "Device");
    assert(ds4_pad_battery(ADDRESS) == 56);
    assert(!unlink(PAD "/type") && !unlink(PAD "/present") && !unlink(PAD "/scope"));
    assert(!unlink(PAD "/capacity") && !rmdir(PAD));
    assert(!unlink(OTHER "/type") && !unlink(OTHER "/capacity") && !rmdir(OTHER));
    assert(!chdir("/") && !rmdir(tmp));
    puts("DS4 identity, per-device battery and bounded force feedback passed");
    return 0;
}
