/* T113Boy fbdev and evdev adapter. The browser gets a one-way input pipe
 * and the visible framebuffer mapping, never privileged device handles. */
#include "panel.h"
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static unsigned char *screen;
static unsigned stride;
static int channel;

static bool display(int fd)
{
    struct fb_fix_screeninfo f;
    struct fb_var_screeninfo v;
    if (ioctl(fd, FBIOGET_FSCREENINFO, &f) || ioctl(fd, FBIOGET_VSCREENINFO, &v))
        return false;
    uint64_t right = 2 * ((uint64_t)v.xoffset + WIDTH * 2);
    uint64_t bottom = (uint64_t)v.yoffset + HEIGHT * 2;
    if (f.type != FB_TYPE_PACKED_PIXELS || f.visual != FB_VISUAL_TRUECOLOR ||
        v.xres != WIDTH * 2 || v.yres != HEIGHT * 2 || v.bits_per_pixel != 16 ||
        v.red.offset != 11 || v.green.offset != 5 || v.blue.offset != 0 ||
        v.red.length != 5 || v.green.length != 6 || v.blue.length != 5 ||
        v.grayscale || v.nonstd || right > f.line_length ||
        (bottom - 1) * f.line_length + right > f.smem_len)
        return false;
    screen = mmap(NULL, f.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (screen == MAP_FAILED) return false;
    stride = f.line_length;
    screen += v.yoffset * stride + v.xoffset * 2;
    return true;
}

void panel_show(uint16_t pixels[HEIGHT][WIDTH])
{
    uint16_t row[WIDTH * 2];
    for (int y = 0; y < HEIGHT; ++y) {
        for (int x = 0; x < WIDTH; ++x)
            row[2*x] = row[2*x+1] = pixels[y][x];
        memcpy(screen + 2*y*stride, row, sizeof(row));
        memcpy(screen + (2*y+1)*stride, row, sizeof(row));
    }
}

static void send_event(struct action_event event)
{
    ssize_t n;
    do n = write(channel, &event, sizeof(event)); while (n < 0 && errno == EINTR);
    if (n != sizeof(event)) _exit(1);
}

static void emit(enum action action, int x, int y)
{
    send_event((struct action_event){action, x, y, 0});
}

enum { SLOTS = 32, DEVICES = 32 };
struct touch {
    struct input_absinfo range[2];
    int pos[SLOTS][2], slot, slots, x, y, origin;
    uint32_t down;
    bool tracking, active, cancel, dragging, mt_report;
};
struct device {
    struct touch touch;
    bool keyboard, pmhid, dropped, direct;
    unsigned shift;
};

static bool bit(const unsigned char *bits, int n)
{
    return bits[n/8] & (1u << (n%8));
}

static bool typing_keyboard(const unsigned char *keys)
{
    return bit(keys, KEY_Q) && bit(keys, KEY_W) && bit(keys, KEY_E) &&
           bit(keys, KEY_SPACE) && bit(keys, KEY_ENTER) && bit(keys, KEY_BACKSPACE);
}

static int scale(int v, struct input_absinfo range, int size)
{
    if (v <= range.minimum) return 0;
    if (v >= range.maximum) return size - 1;
    return ((int64_t)v - range.minimum) * (size - 1) /
           ((int64_t)range.maximum - range.minimum);
}

/* The controller omits coordinates that haven't changed since the last
 * contact. Seed each slot, and ignore a finger already down at launch. */
static uint32_t active_slots(const int *ids, int count)
{
    uint32_t down = 0;
    /* EVIOCGMTSLOTS leaves entries beyond the physical slot count untouched.
     * A zero-filled tail would look like active contacts with tracking ID 0. */
    for (int i = 0; i < count; ++i)
        if (ids[i] >= 0) down |= 1u << i;
    return down;
}

static void sync_slots(int fd, struct touch *t)
{
    int values[SLOTS+1] = {ABS_MT_TRACKING_ID};
    struct input_absinfo slot;
    t->slot = ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot) ? 0 : slot.value;
    t->down = 0;
    t->active = t->dragging = t->mt_report = false;
    t->cancel = true;
    if (t->tracking && !ioctl(fd, EVIOCGMTSLOTS(sizeof(values)), values))
        t->down = active_slots(values + 1, t->slots);
    for (int a = 0; a < 2; ++a) {
        values[0] = a ? ABS_MT_POSITION_Y : ABS_MT_POSITION_X;
        int rc = ioctl(fd, EVIOCGMTSLOTS(sizeof(values)), values);
        for (int i = 0; i < SLOTS; ++i)
            t->pos[i][a] = rc || i >= t->slots ? -1 :
                scale(values[i+1], t->range[a], a ? HEIGHT : WIDTH);
    }
}

static void contact(struct touch *t, struct input_event e)
{
    if (e.type == EV_ABS && e.code == ABS_MT_SLOT) {
        if (!t->tracking && t->down && e.value != t->slot) t->cancel = true;
        t->slot = e.value;
    }
    int s = t->slot;
    if (s < 0 || s >= t->slots) { t->cancel = true; return; }
    if (e.type == EV_ABS && (e.code == ABS_MT_POSITION_X || e.code == ABS_MT_POSITION_Y)) {
        int a = e.code == ABS_MT_POSITION_Y;
        t->pos[s][a] = scale(e.value, t->range[a], a ? HEIGHT : WIDTH);
    }
    if ((t->tracking && e.type == EV_ABS && e.code == ABS_MT_TRACKING_ID) ||
        (!t->tracking && e.type == EV_KEY && e.code == BTN_TOUCH)) {
        if (t->tracking ? e.value >= 0 : e.value != 0) {
            t->cancel = t->down || t->active;
            t->down |= 1u << s;
        } else if (t->tracking) t->down &= ~(1u << s);
        else t->down = 0;
    }
    if (e.type == EV_ABS && e.code == ABS_MT_PRESSURE && e.value == 255)
        t->cancel = true;
    if (e.type == EV_SYN && e.code == SYN_MT_REPORT) {
        if (t->mt_report) t->cancel = true;
        t->mt_report = true;
    }
    if (e.type != EV_SYN || e.code != SYN_REPORT) return;
    t->mt_report = false;
    if (!t->down) {
        if (t->active && !t->cancel && !t->dragging) emit(TAP, t->x, t->y);
        t->active = t->dragging = false;
    } else if (!t->cancel) {
        s = __builtin_ctz(t->down);
        int x = t->pos[s][0], y = t->pos[s][1];
        if (x < 0 || y < 0) return;
        if (!t->active) {
            t->x = x; t->origin = t->y = y; t->active = true;
        } else if (t->dragging || abs(x-t->x) > 12 || abs(y-t->y) > 12) {
            if (t->origin >= BAR)
                send_event((struct action_event){SCROLL, t->x-x, t->y-y, t->origin});
            t->dragging = true; t->x = x; t->y = y;
        }
    }
}

static int character(int code, bool shift)
{
    static const char codes[] = {
        KEY_1,KEY_2,KEY_3,KEY_4,KEY_5,KEY_6,KEY_7,KEY_8,KEY_9,KEY_0,
        KEY_MINUS,KEY_EQUAL,KEY_LEFTBRACE,KEY_RIGHTBRACE,KEY_SEMICOLON,
        KEY_APOSTROPHE,KEY_GRAVE,KEY_BACKSLASH,KEY_COMMA,KEY_DOT,KEY_SLASH,KEY_SPACE
    };
    const char *symbols = shift ? "!@#$%^&*()_+{}:\"~|<>? " : "1234567890-=[];'`\\,./ ";
    for (unsigned i = 0; i < sizeof(codes); ++i)
        if (code == codes[i]) return symbols[i];
    if (code >= KEY_Q && code <= KEY_P) return (shift ? "QWERTYUIOP" : "qwertyuiop")[code-KEY_Q];
    if (code >= KEY_A && code <= KEY_L) return (shift ? "ASDFGHJKL" : "asdfghjkl")[code-KEY_A];
    if (code >= KEY_Z && code <= KEY_M) return (shift ? "ZXCVBNM" : "zxcvbnm")[code-KEY_Z];
    switch (code) {
    case KEY_BACKSPACE: return '\b';
    case KEY_ENTER: case KEY_KPENTER: return '\n';
    case KEY_TAB: return '\t';
    case KEY_LEFT: return 28;
    case KEY_RIGHT: return 29;
    case KEY_DELETE: return 127;
    }
    return 0;
}

static void button(struct device *d, struct input_event e)
{
    if (e.type == EV_ABS && e.value) {
        if (e.code == ABS_HAT0X) emit(MOVE, e.value < 0 ? -1 : 1, 0);
        if (e.code == ABS_HAT0Y) emit(MOVE, 0, e.value < 0 ? -1 : 1);
    }
    if (e.type != EV_KEY) return;
    if (d->keyboard && (e.code == KEY_LEFTSHIFT || e.code == KEY_RIGHTSHIFT)) {
        unsigned mask = e.code == KEY_LEFTSHIFT ? 1 : 2;
        if (e.value) d->shift |= mask;
        else d->shift &= ~mask;
    }
    if (!e.value) return;
    if (d->keyboard) {
        int ch = character(e.code, d->shift != 0);
        if (ch) emit(TYPE, ch, 0);
        else if (e.code == KEY_ESC) emit(BACK_KEY, 0, 0);
        else if (e.code == KEY_UP || e.code == KEY_DOWN)
            emit(SCROLL, 0, e.code == KEY_UP ? -60 : 60);
        return;
    }
    switch (e.code) {
    case KEY_U: case KEY_UP: case BTN_DPAD_UP: emit(MOVE, 0, -1); return;
    case KEY_D: case KEY_DOWN: case BTN_DPAD_DOWN: emit(MOVE, 0, 1); return;
    case KEY_L: case KEY_LEFT: case BTN_DPAD_LEFT: emit(MOVE, -1, 0); return;
    case KEY_R: case KEY_RIGHT: case BTN_DPAD_RIGHT: emit(MOVE, 1, 0); return;
    case BTN_TL: emit(SCROLL, 0, -240); return;
    case BTN_TR: emit(SCROLL, 0, 240); return;
    }
    if (e.value != 1) return;
    switch (e.code) {
    case KEY_A: case KEY_ENTER: emit(SELECT_KEY, 0, 0); break;
    case KEY_B: case KEY_BACKSPACE: emit(BACK_KEY, 0, 0); break;
    /* Match Startup's PMHID button labels and standard external gamepads. */
    case BTN_A: emit(d->pmhid ? BACK_KEY : SELECT_KEY, 0, 0); break;
    case BTN_B: emit(d->pmhid ? SELECT_KEY : BACK_KEY, 0, 0); break;
    case BTN_TRIGGER: if (d->pmhid) emit(BACK_KEY, 0, 0); break;
    case BTN_THUMB: if (d->pmhid) emit(SELECT_KEY, 0, 0); break;
    case KEY_S: case BTN_START: emit(QUIT_KEY, 0, 0); break;
    }
}

static int probe(int index, struct device *d)
{
    char path[48], name[128] = {0};
    unsigned char keys[(KEY_CNT+7)/8] = {0}, props[(INPUT_PROP_CNT+7)/8] = {0};
    snprintf(path, sizeof(path), "/dev/input/event%d", index);
    int fd = open(path, O_RDONLY|O_CLOEXEC|O_NONBLOCK);
    if (fd < 0) return -1;
    memset(d, 0, sizeof(*d));
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
    ioctl(fd, EVIOCGNAME(sizeof(name)-1), name);
    d->pmhid = strstr(name, "PMHID") || strstr(name, "pmhid");
    d->keyboard = !d->pmhid && typing_keyboard(keys);
    struct touch *t = &d->touch;
    unsigned char axes[(ABS_CNT+7)/8] = {0};
    if (ioctl(fd, EVIOCGPROP(sizeof(props)), props) >= 0 &&
        bit(props, INPUT_PROP_DIRECT) && !bit(props, INPUT_PROP_POINTER) &&
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(axes)), axes) >= 0 &&
        bit(axes, ABS_MT_POSITION_X) && bit(axes, ABS_MT_POSITION_Y) &&
        !ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &t->range[0]) &&
        !ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &t->range[1]) &&
        t->range[0].maximum > t->range[0].minimum &&
        t->range[1].maximum > t->range[1].minimum) {
        struct input_absinfo slot;
        t->slots = 1;
        if (bit(axes, ABS_MT_SLOT)) {
            if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot) || slot.minimum != 0 ||
                slot.maximum < 0 || slot.maximum >= SLOTS) return fd;
            t->slots = slot.maximum + 1;
            t->tracking = bit(axes, ABS_MT_TRACKING_ID);
        }
        d->direct = t->tracking || bit(keys, BTN_TOUCH);
        if (d->direct) sync_slots(fd, t);
    }
    return fd;
}

/* Only this process opens devices after startup, including hotplug. */
static void forward_input(pid_t child)
{
    static struct device dev[DEVICES];
    struct pollfd fds[DEVICES+2];
    int notify = inotify_init1(IN_NONBLOCK|IN_CLOEXEC);
    if (notify >= 0 && inotify_add_watch(notify, "/dev/input", IN_CREATE|IN_DELETE|IN_MOVED_TO) < 0) {
        close(notify);
        notify = -1;
    }
    fds[DEVICES+1] = (struct pollfd){.fd=notify, .events=POLLIN};
    for (int i = 0; i < DEVICES; ++i) fds[i] = (struct pollfd){.fd=-1, .events=POLLIN};
    fds[DEVICES] = (struct pollfd){.fd=channel};
    int previous = -1;
    bool scan = true;
    signal(SIGPIPE, SIG_IGN);
    for (;;) {
        if (scan) {
            scan = false;
            int keyboard = 0;
            for (int i = 0; i < DEVICES; ++i) {
                if (fds[i].fd < 0) fds[i].fd = probe(i, &dev[i]);
                if (fds[i].fd >= 0 && dev[i].keyboard) keyboard = 1;
            }
            if (keyboard != previous) emit(KEYBOARD, keyboard, 0);
            previous = keyboard;
        }
        int ready = poll(fds, DEVICES+2, notify < 0 ? 500 : 5000);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0 || fds[DEVICES].revents) break;
        if (!ready || fds[DEVICES+1].revents) {
            char changes[4096];
            if (ready && read(notify, changes, sizeof(changes)) < 0 && errno != EAGAIN) {
                close(notify);
                fds[DEVICES+1].fd = notify = -1;
            }
            scan = true;
            continue;
        }
        for (int i = 0; i < DEVICES; ++i) {
            if (!fds[i].revents) continue;
            struct input_event events[32];
            int fd = fds[i].fd;
            ssize_t n = read(fd, events, sizeof(events));
            if (n <= 0) {
                if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
                close(fd); fds[i].fd = -1; scan = true;
                continue;
            }
            struct device *d = &dev[i];
            for (int j = 0; j < n / (int)sizeof(*events); ++j) {
                struct input_event e = events[j];
                if (e.type == EV_SYN && e.code == SYN_DROPPED) d->dropped = true;
                if (d->dropped) {
                    if (e.type == EV_SYN && e.code == SYN_REPORT) {
                        d->dropped = false; d->shift = 0;
                        if (d->direct) sync_slots(fd, &d->touch);
                    }
                } else if (d->direct) contact(&d->touch, e);
                else button(d, e);
            }
        }
    }
    int status = 0;
    while (waitpid(child, &status, 0) < 0) if (errno != EINTR) _exit(1);
    _exit(WIFEXITED(status) ? WEXITSTATUS(status) : 1);
}

bool panel_init(void)
{
    int fd = open("/dev/fb0", O_RDWR|O_CLOEXEC);
    if (fd < 0 || !display(fd)) return false;
    close(fd);
    int ends[2];
    if (pipe(ends)) return false;
    pid_t child = fork();
    if (child < 0) return false;
    if (child) {
        close(ends[0]);
        channel = ends[1];
        forward_input(child);
    }
    close(ends[1]);
    channel = ends[0];
    if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0)) return false;
    if (geteuid() == 0 && (setgroups(0, NULL) || setgid(65534) || setuid(65534)))
        return false;
    return chdir("/") == 0;
}

bool panel_next(int timeout, struct action_event *event)
{
    struct pollfd fd = {.fd=channel, .events=POLLIN};
    if (poll(&fd, 1, timeout) <= 0) return false;
    if (read(channel, event, sizeof(*event)) != sizeof(*event))
        event->action = QUIT_KEY;
    return true;
}
