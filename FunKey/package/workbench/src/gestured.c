#define _GNU_SOURCE
#include "battery.h"
#include "gesture.h"
#include "overlay.h"
#include "system_menu.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <sys/wait.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { SLOTS = 32 };
struct sensor {
    struct input_absinfo x, y, slots;
    struct point p[SLOTS];
    struct trace trace;
    bool dropped, released;
};

static int scale(int value, struct input_absinfo axis)
{
    if (value < axis.minimum || value > axis.maximum) return -1;
    return ((int64_t)value-axis.minimum)*1000 / ((int64_t)axis.maximum-axis.minimum);
}

static bool sync_sensor(int fd, struct sensor *s)
{
    *s = (struct sensor){0};
    int id[SLOTS+1] = {ABS_MT_TRACKING_ID}, x[SLOTS+1] = {ABS_MT_POSITION_X},
        y[SLOTS+1] = {ABS_MT_POSITION_Y};
    if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &s->slots) ||
        s->slots.minimum || s->slots.maximum >= SLOTS || s->slots.maximum < 2 ||
        ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &s->x) || s->x.maximum <= s->x.minimum ||
        ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &s->y) || s->y.maximum <= s->y.minimum ||
        ioctl(fd, EVIOCGMTSLOTS(sizeof(id)), id) ||
        ioctl(fd, EVIOCGMTSLOTS(sizeof(x)), x) || ioctl(fd, EVIOCGMTSLOTS(sizeof(y)), y))
        return false;
    for (int i = 0; i <= s->slots.maximum; i++) {
        s->p[i] = (struct point){id[i+1], scale(x[i+1], s->x), scale(y[i+1], s->y)};
        if (id[i+1] >= 0) s->trace.cancelled = true;
    }
    return true;
}

static int sensor_open(struct sensor *s)
{
    DIR *dir = opendir("/dev/input");
    if (!dir) return -1;
    struct dirent *e;
    int fd = -1;
    while ((e = readdir(dir))) {
        if (strncmp(e->d_name, "event", 5)) continue;
        fd = openat(dirfd(dir), e->d_name, O_RDONLY|O_CLOEXEC);
        if (fd < 0) continue;
        char name[128] = {0};
        if (ioctl(fd, EVIOCGNAME(sizeof(name)-1), name) > 0 &&
            !strcmp(name, "touch_sub_dev") && sync_sensor(fd, s)) break;
        close(fd);
        fd = -1;
    }
    closedir(dir);
    return fd;
}

static enum gesture process(struct sensor *s, struct input_event e)
{
    if (e.type == EV_SYN && e.code == SYN_DROPPED) s->dropped = true;
    if (s->dropped) return NONE;
    if (e.type == EV_ABS) {
        if (e.code == ABS_MT_SLOT) s->slots.value = e.value;
        int slot = s->slots.value;
        if (slot < 0 || slot > s->slots.maximum) { s->trace.cancelled = true; return NONE; }
        struct point *p = &s->p[slot];
        if (e.code == ABS_MT_POSITION_X) p->x = scale(e.value, s->x);
        if (e.code == ABS_MT_POSITION_Y) p->y = scale(e.value, s->y);
        if (e.code == ABS_MT_PRESSURE && e.value == 255) s->trace.cancelled = true;
        if (e.code == ABS_MT_TRACKING_ID) {
            if (e.value < 0) s->released = true;
            else if (s->released || p->id >= 0) s->trace.cancelled = true;
            p->id = e.value;
        }
    }
    if (e.type != EV_SYN || e.code != SYN_REPORT) return NONE;
    struct point active[SLOTS];
    int n = 0;
    for (int i = 0; i <= s->slots.maximum; i++)
        if (s->p[i].id >= 0) active[n++] = s->p[i];
    if (!n) s->released = false;
    return gesture_frame(&s->trace, active, n,
                         (uint32_t)e.input_event_sec * 1000u + e.input_event_usec/1000);
}

bool screenshot(void);

static int launcher_menu(char command)
{
    int fd = socket(AF_UNIX, SOCK_DGRAM|SOCK_CLOEXEC|SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    int n = sendto(fd, &command, 1, 0, (const struct sockaddr *)&menu_addr, sizeof(menu_addr));
    int error = errno;
    close(fd);
    return n == 1 ? 0 : -error;
}

/* Keep reading gestures while the separate menu owns the display. */
static pid_t overlay;
static void game_menu(bool returning)
{
    if (overlay > 0) return;
    overlay = fork();
    if (!overlay) {
        execl("/usr/bin/t113boy-startup", "t113boy-startup", returning ? "--return-menu" : "--game-menu", (char *)NULL);
        _exit(127);
    }
}

static void dispatch(enum gesture g)
{
    struct controls c;
    if (g == NONE || controls_load(&c) || !c.enabled) return;
    enum action a = c.binding[g];
    if (a == SCREENSHOT) {
        launcher_menu('I');
        if (!screenshot()) fprintf(stderr,"Cannot save Gallery screenshot\n");
    } else if (a == SYSTEM_MENU || a == TO_STARTUP || a == OPEN_POWER || a == OPEN_SETTINGS) {
        char cmd = a == TO_STARTUP ? 'H' : a == OPEN_POWER ? 'P' : a == OPEN_SETTINGS ? 'S' : 'M';
        int rc = launcher_menu(cmd);
        if (rc == -ECONNREFUSED || rc == -ENOENT) game_menu(a == TO_STARTUP);
    } else if (a != DISABLED) {
        adjust_control(a);
        launcher_menu('I');
    }
}

/* Use the same supervised menu that a gesture would open. The child
 * revalidates the running emulator and restores it on menu failure. */
static void check_game_battery(void)
{
    int pid = overlay_target();
    if (pid <= 1) return;
    battery_tick();
    if (battery_warning_due(pid)) game_menu(false);
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--menu")) return launcher_menu('M') != 0;
    if (argc != 1) return 1;
    struct sensor s;
    int fd = -1;
    uint64_t next_power = 0, next_sensor = 0;
    for (;;) {
        struct timespec ts;
        if (clock_gettime(CLOCK_MONOTONIC, &ts)) return 1;
        uint64_t now = (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
        if (overlay > 0 && waitpid(overlay, NULL, WNOHANG) == overlay) overlay = 0;
        if (now >= next_power) {
            check_game_battery();
            next_power = now + 5000;
        }
        if (fd < 0 && now >= next_sensor) {
            fd = sensor_open(&s);
            next_sensor = now + 2000;
        }
        /* Battery sampling must still run when no touch events arrive,
         * including on devices controlled entirely with the D-pad. */
        uint64_t next = fd < 0 && next_sensor < next_power ? next_sensor : next_power;
        int delay = (int)(next - now);
        if (overlay > 0 && delay > 200) delay = 200;
        struct pollfd p = { .fd = fd, .events = POLLIN };
        int ready = poll(&p, 1, delay);
        if (ready < 0 && errno != EINTR) return 1;
        if (ready <= 0) continue;
        struct input_event e;
        if ((p.revents & POLLIN) && read(fd, &e, sizeof(e)) == sizeof(e)) {
            dispatch(process(&s, e));
            if (!s.dropped || e.type != EV_SYN || e.code != SYN_REPORT || sync_sensor(fd, &s))
                continue;
        }
        close(fd);
        fd = -1;
    }
}
