/* Inspect DS4 gamepad nodes. Only --rumble opens a candidate for writing.
 * Always use the input driver's FF API so it owns output report framing. */
#define _POSIX_C_SOURCE 200809L
#include "ds4_pad.h"
#include "gamepad.h"
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>

static bool ds4_identity(struct input_id id, const char *name)
{
    if (id.bustype != BUS_USB && id.bustype != BUS_BLUETOOTH) return false;
    if (id.vendor == 0x054c &&
        (id.product == 0x05c4 || id.product == 0x09cc || id.product == 0x0ba0))
        return true;
    return id.bustype == BUS_BLUETOOTH && !strcmp(name, "Pocket 74 DS4");
}

static bool has_rumble(int fd)
{
    unsigned char ff[(FF_CNT+7)/8] = {0};
    return ioctl(fd, EVIOCGBIT(EV_FF, sizeof ff), ff) >= 0 &&
           (ff[FF_RUMBLE/8] & (1u << (FF_RUMBLE%8)));
}

static int pulse(int fd)
{
    struct ff_effect effect = {
        .type = FF_RUMBLE, .id = -1, .replay.length = 200,
        .u.rumble = {.strong_magnitude = 0x6000, .weak_magnitude = 0x4000}
    };
    if (ioctl(fd, EVIOCSFF, &effect) < 0) return -1;
    struct input_event play = {.type = EV_FF, .code = effect.id, .value = 1};
    ssize_t n = write(fd, &play, sizeof play);
    int error = n < 0 ? errno : n == sizeof play ? 0 : EIO;
    if (!error) {
        struct timespec wait = {.tv_nsec = 220000000};
        while (nanosleep(&wait, &wait) < 0 && errno == EINTR) {}
    }
    if (ioctl(fd, EVIOCRMFF, effect.id) < 0 && !error) return -1;
    if (error) { errno = error; return -1; }
    return 0;
}

int main(int argc, char **argv)
{
    bool rumble = argc >= 2 && !strcmp(argv[1], "--rumble");
    const char *target = argc == 3 ? argv[2] : NULL;
    if (argc < 2 || argc > 3 || (!rumble && strcmp(argv[1], "--status")) ||
        (target && !ds4_pad_address(target))) {
        fprintf(stderr, "Usage: t113-ds4-pad --status|--rumble [controller-MAC]\n");
        return 2;
    }
    DIR *dir = opendir("/dev/input");
    if (!dir) { perror("/dev/input"); return 1; }
    bool found = false;
    int rc = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        const char *node = entry->d_name;
        if (strncmp(node, "event", 5) || !node[5] ||
            strspn(node+5, "0123456789") != strlen(node+5)) continue;
        int flags = (rumble ? O_RDWR : O_RDONLY) | O_CLOEXEC | O_NONBLOCK | O_NOFOLLOW;
        int fd = openat(dirfd(dir), node, flags);
        if (fd < 0) continue;
        struct input_id id;
        struct gamepad pad;
        char name[128] = {0}, uniq[128] = {0};
        ioctl(fd, EVIOCGNAME(sizeof name-1), name);
        ioctl(fd, EVIOCGUNIQ(sizeof uniq-1), uniq);
        if (ioctl(fd, EVIOCGID, &id) < 0 || !ds4_identity(id, name) ||
            (target && strcasecmp(target, uniq)) || !pad_probe(fd, &pad)) {
            close(fd);
            continue;
        }
        found = true;
        bool ff = has_rumble(fd);
        int battery = ds4_pad_battery(uniq);
        printf("/dev/input/%s %s %04x:%04x %s battery=", node,
               id.bustype == BUS_USB ? "USB" : "Bluetooth", id.vendor, id.product,
               ds4_pad_address(uniq) ? uniq : "(no MAC)");
        if (battery < 0) printf("unknown");
        else printf("%d%%", battery);
        printf(" rumble=%s\n", ff ? "available" : "unavailable");
        if (rumble) {
            if (!ff) {
                fprintf(stderr, "This input driver does not advertise FF_RUMBLE\n");
                rc = 1;
            } else if (pulse(fd) < 0) {
                perror("DS4 rumble");
                rc = 1;
            }
        }
        close(fd);
        if (rumble) break; /* One short test on one gamepad. */
    }
    closedir(dir);
    if (!found) {
        puts("No matching DualShock 4 gamepad connected");
        if (rumble) rc = 1;
    }
    return rc;
}
