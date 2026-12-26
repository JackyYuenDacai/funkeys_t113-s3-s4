/* Build with the target SDL headers, link with -lSDL and run under qemu-arm
 * with the target sysroot. No physical input devices are accessed. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/inotify.h>
#include <SDL.h>
#include "gamepad.h"

static int connected, replaced, opens, closes;

static FILE *input_name(const char *path, const char *mode)
{
    static char jack[] = "audiocodec sunxi Audio Jack\n";
    static char motion[] = "Wireless Controller Motion Sensors\n";
    static char pad[] = "Wireless Controller\n";
    if (!strcmp(path, "/sys/class/input/event1/device/name"))
        return fmemopen(jack, strlen(jack), mode);
    if (!strcmp(path, "/sys/class/input/event4/device/name"))
        return fmemopen(motion, strlen(motion), mode);
    if (connected && !strcmp(path, "/sys/class/input/event7/device/name"))
        return fmemopen(pad, strlen(pad), mode);
    return NULL;
}

static int input_open(const char *path, int flags)
{
    assert(!strcmp(path, "/dev/input/event7") && (flags & O_NONBLOCK));
    opens++;
    return 42;
}

static int input_close(int fd)
{
    assert(fd == 42);
    closes++;
    return 0;
}

static int input_name_ioctl(int fd, unsigned long request, char *name)
{
    assert(fd == 42 && request == EVIOCGNAME(127));
    strcpy(name, replaced ? "touch_sub_dev" : "Wireless Controller");
    return strlen(name) + 1;
}

static bool input_probe(int fd, struct gamepad *pad)
{
    assert(fd == 42 && !replaced);
    return true;
}

static int pending;
static int input_watch(int fd, const char *path, uint32_t mask)
{
    assert(fd == 17 && !strcmp(path, "/dev/input") && (mask & IN_CREATE));
    return 1;
}

static ssize_t input_read(int fd, void *buf, size_t size)
{
    assert(fd == 17);
    if (!pending) return -1;
    memset(buf, 0, size);
    pending = 0;
    return sizeof(struct inotify_event);
}

#define inotify_init1(flags) 17
#define inotify_add_watch input_watch
#define read input_read
#define fopen input_name
#define open input_open
#define close input_close
#define ioctl input_name_ioctl
#define pad_probe input_probe
#include "../t113_pad.h"

int main(void)
{
    struct gamepad pad;
    assert(pad_scan_due(100));
    assert(!pad_scan_due(116));
    pending = 1;
    assert(pad_scan_due(132)); /* Hotplug overrides the fallback timer. */
    assert(!pad_scan_due(1131));
    assert(pad_scan_due(1132));
    assert(open_pad(&pad) < 0 && !opens && !closes);
    connected = replaced = 1; /* Node changed since sysfs lookup. */
    assert(open_pad(&pad) < 0 && opens == 1 && closes == 1);
    replaced = 0;
    assert(open_pad(&pad) == 42 && opens == 2 && closes == 1);
    return 0;
}
