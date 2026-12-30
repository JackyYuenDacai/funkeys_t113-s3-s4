/* Linux adapter for the G1392 panel. Keep the LCD mode unchanged. */
#define _POSIX_C_SOURCE 200809L
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

#include "lvgl.h"
#include "wb.h"
#include "motion.h"
#include "render.h"
#include "appearance.h"
#include "system_menu.h"
#include "overlay.h"
#include "gamepad.h"
#include "t113_crop.h"
#include "present.h"
#include "controller.h"
#include <sys/wait.h>

#if LV_COLOR_DEPTH != 16 || LV_COLOR_16_SWAP || LV_TICK_CUSTOM
#error Workbench requires native RGB565 and the LVGL software tick
#endif

enum { PANEL_W = 1080, PANEL_H = 1240, MAX_INPUTS = 8, INPUT_RETRY_MS = 1000 };
static lv_color_t pixels[PANEL_W * PANEL_H];
static struct presentation pages;
static struct fb_var_screeninfo mode;
static int display_fd;
static struct fb_fix_screeninfo fix;
static uint8_t *mapping, *visible;
static volatile sig_atomic_t interrupted;

static void stop(int sig)
{
    (void)sig;
    interrupted = 1;
}

static bool compatible(const struct fb_var_screeninfo *v)
{
    if (fix.type != FB_TYPE_PACKED_PIXELS || fix.visual != FB_VISUAL_TRUECOLOR ||
        v->bits_per_pixel != 16 || v->grayscale || v->nonstd ||
        v->red.offset != 11 || v->red.length != 5 || v->red.msb_right ||
        v->green.offset != 5 || v->green.length != 6 || v->green.msb_right ||
        v->blue.offset != 0 || v->blue.length != 5 || v->blue.msb_right ||
        v->xres != PANEL_W || v->yres != PANEL_H)
        return false;

    /* Validate the visible page, including padding and a nonzero pan offset,
     * before converting any address calculation to 32-bit size_t. */
    uint64_t right = (uint64_t)v->xoffset + PANEL_W;
    uint64_t bottom = (uint64_t)v->yoffset + PANEL_H;
    return right <= v->xres_virtual && bottom <= v->yres_virtual &&
           right * sizeof(lv_color_t) <= fix.line_length &&
           (bottom - 1) * fix.line_length + right * sizeof(lv_color_t) <= fix.smem_len;
}

static int open_fb(struct fb_var_screeninfo *resume_crop)
{
    struct fb_var_screeninfo var;
    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0 || ioctl(fd, FBIOGET_FSCREENINFO, &fix) < 0 ||
        ioctl(fd, FBIOGET_VSCREENINFO, &var) < 0) {
        perror("workbench: fb0");
    } else if (!compatible(&var)) {
        fprintf(stderr, "workbench: fb0 is not a usable 1080x1240 RGB565 display\n");
    } else {
        mapping = mmap(NULL, fix.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (mapping != MAP_FAILED) {
            /* A stopped PicoArch (or a crashed game) can leave a native
             * source rectangle on this page. Expand only the crop for UI. */
            struct fb_var_screeninfo crop;
            if (t113_read_crop(&var, &crop) &&
                (crop.xres != var.xres || crop.yres != var.yres)) {
                if (ioctl(fd, FBIOPAN_DISPLAY, &var) < 0) {
                    munmap(mapping, fix.smem_len);
                    close(fd);
                    return -1;
                }
                if (resume_crop) *resume_crop = crop;
            }
            visible = mapping + var.yoffset * fix.line_length + var.xoffset * sizeof(lv_color_t);
            mode = var;
            display_fd = fd;
            /* The overlay borrows only the paused game's current page. */
            present_begin(&pages, !resume_crop && two_pages(&var, &fix));
            return fd;
        }
        perror("workbench: mmap fb0");
    }
    if (fd >= 0)
        close(fd);
    return -1;
}

static void present(void)
{
    struct damage copy;
    present_damage(&pages, &copy);
    if (pages.flip) {
        struct fb_var_screeninfo pan = mode;
        pan.yoffset = mode.yoffset ? 0 : PANEL_H;
        uint8_t *back = mapping + pan.yoffset * fix.line_length;
        damage_copy(back, fix.line_length, pixels, &copy);
        /* sunxi_fb_pan_display waits for the display update. Only reuse
         * the old front after this call returns. */
        if (!ioctl(display_fd, FBIOPAN_DISPLAY, &pan)) {
            visible = back;
            mode.yoffset = pan.yoffset;
            return;
        }
        perror("Startup: page flip failed, using visible page");
        pages.flip = false;
    }
    damage_copy(visible, fix.line_length, pixels, &copy);
}

static void show_motion(const struct damage *changed)
{
    damage_merge(&pages.dirty, changed);
    present();
}

static void flush(lv_disp_drv_t *driver, const lv_area_t *area, lv_color_t *src)
{
    /* LVGL 8 direct mode passes the whole canvas and keeps the actual
     * changed area in the draw context until flush returns. */
    const lv_area_t *clip = driver->draw_ctx->clip_area;
    if (src != pixels || !clip || clip->x1 < 0 || clip->y1 < 0 ||
        clip->x2 >= PANEL_W || clip->y2 >= PANEL_H ||
        clip->x1 > clip->x2 || clip->y1 > clip->y2 ||
        lv_area_get_width(area) != PANEL_W || lv_area_get_height(area) != PANEL_H) {
        interrupted = 1;
    } else {
        damage_add(&pages.dirty, clip);
        if (lv_disp_flush_is_last(driver)) present();
    }
    lv_disp_flush_ready(driver);
}

/* SDL and several other launch targets start writing at offset zero. */
static bool handoff(void)
{
    if (!present_handoff(display_fd, &mode, &fix, mapping, pixels)) {
        fprintf(stderr, "Startup: cannot confirm framebuffer page zero, cancelling launch\n");
        return false;
    }
    return true;
}

static bool has(const unsigned char *bits, unsigned code)
{
    return bits[code / 8] & (1u << (code % 8));
}

/* Ignore power switches, gesture-only touchscreens and other devices
 * that report EV_KEY but cannot navigate and leave the panel. */
static int pmhid_fd = -1;

static bool controller(int fd)
{
    unsigned char k[(KEY_CNT + 7) / 8] = {0}, a[(ABS_CNT + 7) / 8] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(k)), k) < 0)
        return false;
    char name[128] = {0};
    if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) > 0 &&
        (strstr(name, "PMHID") || strstr(name, "pmhid")))
        pmhid_fd = fd;
    bool select = has(k, KEY_A) || has(k, KEY_ENTER) || has(k, BTN_A) ||
                  (pmhid_fd == fd && has(k, BTN_THUMB));
    bool back = has(k, KEY_B) || has(k, KEY_BACKSPACE) || has(k, BTN_B) ||
                (pmhid_fd == fd && has(k, BTN_TRIGGER));
    if (!select || !back)
        return false;
    return (has(k, KEY_U) && has(k, KEY_D) && has(k, KEY_L) && has(k, KEY_R)) ||
           (has(k, KEY_UP) && has(k, KEY_DOWN) && has(k, KEY_LEFT) && has(k, KEY_RIGHT)) ||
           (has(k, BTN_DPAD_UP) && has(k, BTN_DPAD_DOWN) &&
            has(k, BTN_DPAD_LEFT) && has(k, BTN_DPAD_RIGHT)) ||
           (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(a)), a) >= 0 &&
            has(a, ABS_HAT0X) && has(a, ABS_HAT0Y));
}

/* G1392/LGE uses direct protocol-B slots. The driver may omit unchanged
 * coordinates, so retain them per slot across successive taps. */
enum { SLOTS = 32, TAP_SLOP = 36 };
static struct {
    struct input_absinfo x, y;
    int slot, x0, y0, xs[SLOTS], ys[SLOTS];
    uint32_t down;
    bool tracking, pending, cancel, dropped, mt_report;
} touch;
static int touch_fd = -1;

static bool pressed(int fd, int key)
{
    unsigned char keys[(KEY_CNT + 7) / 8] = {0};
    return ioctl(fd, EVIOCGKEY(sizeof(keys)), keys) >= 0 && has(keys, key);
}

static int scale_coord(int value, const struct input_absinfo *axis, int size)
{
    if (value < axis->minimum || value > axis->maximum) return -1;
    return ((int64_t)value - axis->minimum) * (size - 1) /
           ((int64_t)axis->maximum - axis->minimum);
}

/* Ignore contacts already held at startup and any overlapping a lost report. */
static void sync_touch(int fd)
{
    struct input_absinfo slot = {0};
    touch.down = 0;
    touch.pending = false;
    touch.mt_report = false;
    touch.cancel = true;
    touch.slot = 0;
    if (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot) == 0)
        touch.slot = slot.value;
    int x[SLOTS + 1] = {ABS_MT_POSITION_X}, y[SLOTS + 1] = {ABS_MT_POSITION_Y};
    int id[SLOTS + 1] = {ABS_MT_TRACKING_ID};
    bool xy = ioctl(fd, EVIOCGMTSLOTS(sizeof(x)), x) == 0 &&
              ioctl(fd, EVIOCGMTSLOTS(sizeof(y)), y) == 0;
    if (touch.tracking && ioctl(fd, EVIOCGMTSLOTS(sizeof(id)), id) == 0) {
        for (int i = 0; i < SLOTS && i <= slot.maximum; ++i)
            if (id[i + 1] >= 0) touch.down |= 1u << i;
    } else if (pressed(fd, BTN_TOUCH)) {
        touch.down = 1;
    }
    for (int i = 0; i < SLOTS; ++i) {
        touch.xs[i] = xy ? scale_coord(x[i + 1], &touch.x, PANEL_W) : -1;
        touch.ys[i] = xy ? scale_coord(y[i + 1], &touch.y, PANEL_H) : -1;
    }
}

static bool touchscreen(int fd)
{
    unsigned char props[(INPUT_PROP_CNT + 7) / 8] = {0}, k[(KEY_CNT + 7) / 8] = {0};
    unsigned char axes[(ABS_CNT + 7) / 8] = {0};
    struct input_absinfo slot;
    if (touch_fd >= 0 || ioctl(fd, EVIOCGPROP(sizeof(props)), props) < 0 ||
        !has(props, INPUT_PROP_DIRECT) || has(props, INPUT_PROP_POINTER) ||
        ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(axes)), axes) < 0 ||
        !has(axes, ABS_MT_POSITION_X) || !has(axes, ABS_MT_POSITION_Y) ||
        ioctl(fd, EVIOCGABS(ABS_MT_POSITION_X), &touch.x) < 0 ||
        ioctl(fd, EVIOCGABS(ABS_MT_POSITION_Y), &touch.y) < 0 ||
        touch.x.maximum <= touch.x.minimum || touch.y.maximum <= touch.y.minimum)
        return false;
    bool slots = has(axes, ABS_MT_SLOT);
    if (slots && (ioctl(fd, EVIOCGABS(ABS_MT_SLOT), &slot) < 0 ||
                  slot.minimum != 0 || slot.maximum >= SLOTS)) return false;
    touch.tracking = slots && has(axes, ABS_MT_TRACKING_ID);
    if (!touch.tracking && (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(k)), k) < 0 ||
                            !has(k, BTN_TOUCH))) return false;
    touch_fd = fd;
    sync_touch(fd);
    return true;
}

static void touch_event(const struct input_event *e)
{
    if (e->type == EV_SYN && e->code == SYN_DROPPED) touch.dropped = true;
    if (touch.dropped) {
        if (e->type == EV_SYN && e->code == SYN_REPORT) {
            sync_touch(touch_fd);
            touch.dropped = false;
        }
        return;
    }
    if (e->type == EV_ABS && e->code == ABS_MT_SLOT) {
        if (!touch.tracking && touch.down && touch.slot != e->value)
            touch.cancel = true;
        touch.slot = e->value;
    }
    int s = touch.slot;
    if (s < 0 || s >= SLOTS) { touch.cancel = true; return; }
    if (e->type == EV_ABS && e->code == ABS_MT_POSITION_X)
        touch.xs[s] = scale_coord(e->value, &touch.x, PANEL_W);
    if (e->type == EV_ABS && e->code == ABS_MT_POSITION_Y)
        touch.ys[s] = scale_coord(e->value, &touch.y, PANEL_H);
    if ((touch.tracking && e->type == EV_ABS && e->code == ABS_MT_TRACKING_ID) ||
        (!touch.tracking && e->type == EV_KEY && e->code == BTN_TOUCH)) {
        if (e->value >= (touch.tracking ? 0 : 1)) {
            touch.cancel = touch.down != 0 || touch.pending;
            touch.down |= 1u << s;
        } else if (touch.tracking) {
            touch.down &= ~(1u << s);
        } else {
            touch.down = 0;
        }
    }
    if (e->type == EV_ABS && e->code == ABS_MT_PRESSURE && e->value == 255)
        touch.cancel = true; /* LGE palm cancellation */
    if (e->type == EV_SYN && e->code == SYN_MT_REPORT) {
        if (touch.mt_report) touch.cancel = true;
        touch.mt_report = true;
    }
    if (e->type != EV_SYN || e->code != SYN_REPORT) return;
    touch.mt_report = false;
    int x = touch.xs[s], y = touch.ys[s];
    if (touch.pending && (abs(x - touch.x0) > TAP_SLOP || abs(y - touch.y0) > TAP_SLOP))
        touch.cancel = true;
    if (!touch.down) {
        if (touch.pending && !touch.cancel) wb_tap(touch.x0, touch.y0);
        touch.pending = false;
    } else if (!touch.cancel) {
        if (!touch.pending) {
            touch.x0 = x;
            touch.y0 = y;
            touch.pending = true;
        }
        if (x < 0 || y < 0) touch.cancel = true;
    }
}

static struct gamepad pads[MAX_INPUTS];
static bool is_pad[MAX_INPUTS];

/* The PMHID's button 1 is labelled A. Preserve the original Startup defaults
 * and the external controller's South / East layout. */
static enum controller_button button_for(int fd, int index)
{
    static const enum controller_button layout[PAD_COUNT] = {
        [PAD_A]=CTRL_A, [PAD_B]=CTRL_B, [PAD_X]=CTRL_X, [PAD_Y]=CTRL_Y,
        [PAD_L]=CTRL_L, [PAD_R]=CTRL_R, [PAD_L2]=CTRL_L2, [PAD_R2]=CTRL_R2,
        [PAD_START]=CTRL_START, [PAD_MENU]=CTRL_MENU, [PAD_SELECT]=CTRL_SELECT
    };
    if (fd == pmhid_fd && index == PAD_A) return CTRL_B;
    if (fd == pmhid_fd && index == PAD_B) return CTRL_A;
    return layout[index];
}

static void attach_pad(int fd, struct gamepad *pad)
{
    bool onboard = fd == pmhid_fd;
    char name[128] = {0}, uniq[128] = {0};
    struct input_id id = {0};
    ioctl(fd, EVIOCGNAME(sizeof(name)-1), name);
    ioctl(fd, EVIOCGUNIQ(sizeof(uniq)-1), uniq);
    ioctl(fd, EVIOCGID, &id);
    /* Prefer the device unique ID where present. Identical USB devices
     * without a serial number share one model profile. */
    uint32_t hash = 2166136261u;
    const unsigned char *fields[] = {(unsigned char *)&id, (unsigned char *)name,
                                     (unsigned char *)uniq};
    size_t lengths[] = {sizeof(id), sizeof(name), sizeof(uniq)};
    for (int i = 0; i < 3; ++i)
        for (size_t j = 0; j < lengths[i]; ++j)
            hash = (hash ^ fields[i][j]) * 16777619u;
    unsigned char keys[(KEY_CNT+7)/8] = {0};
    unsigned available = (1u << CTRL_A) | (1u << CTRL_B);
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
    for (int i = PAD_A; i < PAD_COUNT; ++i)
        if (has(keys, pad_codes[i])) available |= 1u << button_for(fd, i);
    bool stick = onboard ? !access("/dev/pmhid-67-joy_x", R_OK) &&
                            !access("/dev/pmhid-67-joy_y", R_OK) :
        pad->axis[0].maximum > pad->axis[0].minimum &&
        pad->axis[1].maximum > pad->axis[1].minimum;
    controller_attach(fd, hash, onboard ? "T113Boy" : (*name ? name : "Gamepad"),
                      available, onboard, stick);
    if (!onboard && stick)
        for (int i = 0; i < 2; ++i)
            controller_axis(fd, i, pad_normalize(&pad->axis[i], pad->axis[i].value));
}

/* Avoid evdev's blocking close on unrelated nodes when a controller
 * appears. Retain capability probing for unknown or unreadable devices. */
static bool auxiliary_input(const char *event)
{
    char path[96], name[128];
    int n = snprintf(path, sizeof(path), "/sys/class/input/%s/device/name", event);
    if (n < 0 || n >= (int)sizeof(path)) return false;
    FILE *info = fopen(path, "r");
    if (!info) return false;
    bool read_name = fgets(name, sizeof(name), info) != NULL;
    fclose(info);
    if (!read_name) return false;
    name[strcspn(name, "\n")] = 0;
    return !strcmp(name, "audiocodec sunxi Audio Jack") ||
           !strcmp(name, "sunxi-keyboard") ||
           !strcmp(name, "Wireless Controller Touchpad") ||
           !strcmp(name, "Wireless Controller Motion Sensors");
}

static void remove_input(struct pollfd *inputs, int *count, int i)
{
    int fd = inputs[i].fd;
    if (is_pad[i]) controller_detach(fd);
    if (fd == pmhid_fd) pmhid_fd = -1;
    if (fd == touch_fd) {
        touch_fd = -1;
        memset(&touch, 0, sizeof(touch));
    }
    close(fd);
    int tail = --*count;
    inputs[i] = inputs[tail];
    pads[i] = pads[tail];
    is_pad[i] = is_pad[tail];
}

/* Evdev can reuse an event number while a descriptor for the unlinked
 * device is still open. Compare the devtmpfs inode as well as the minor.
 * Cache only known non-controllers, never a failed open or probe. */
struct input_node { dev_t device, number; ino_t inode; };

static bool same_input(struct input_node node, const struct stat *st)
{
    return node.device == st->st_dev && node.number == st->st_rdev && node.inode == st->st_ino;
}

static int scan_inputs(struct pollfd *inputs, int n)
{
    static struct input_node ignored[32];
    DIR *dir = opendir("/dev/input");
    if (!dir)
        return n;
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        if (strncmp(entry->d_name, "event", 5))
            continue;
        struct stat st, current;
        if (fstatat(dirfd(dir), entry->d_name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISCHR(st.st_mode)) continue;
        struct input_node node = {st.st_dev, st.st_rdev, st.st_ino};
        struct input_node *skip = &ignored[st.st_rdev % 32];
        int i = 0;
        while (i < n && (fstat(inputs[i].fd, &current) || current.st_rdev != st.st_rdev)) i++;
        if (i < n) {
            if (same_input(node, &current)) continue;
            remove_input(inputs, &n, i);
        }
        if (n == MAX_INPUTS || same_input(*skip, &st)) continue;
        if (auxiliary_input(entry->d_name)) {
            *skip = node;
            continue;
        }
        int fd = openat(dirfd(dir), entry->d_name, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0)
            continue;
        bool accepted = touchscreen(fd) || controller(fd);
        errno = 0;
        if (fd == pmhid_fd) {
            pads[n] = (struct gamepad){0};
            is_pad[n] = accepted;
        } else is_pad[n] = fd != touch_fd && pad_probe(fd, &pads[n]);
        if (is_pad[n]) attach_pad(fd, &pads[n]);
        if (accepted || is_pad[n])
            inputs[n++] = (struct pollfd){.fd = fd, .events = POLLIN};
        else {
            if (!errno) *skip = node;
            if (fd == pmhid_fd) pmhid_fd = -1;
            close(fd);
        }
    }
    closedir(dir);
    return n;
}

/* /etc/fkgpiod.conf maps the pad to U/D/L/R, A/B, S and Q. Also accept
 * physical keyboards and gamepads, without taking exclusive input access. */
static void dispatch(const struct input_event *e)
{
    if (e->type == EV_ABS && e->value != 0) {
        if (e->code == ABS_HAT0X) wb_key(e->value < 0 ? WB_LEFT : WB_RIGHT);
        if (e->code == ABS_HAT0Y) wb_key(e->value < 0 ? WB_UP : WB_DOWN);
        return;
    }
    if (e->type != EV_KEY || (e->value != 1 && e->value != 2))
        return;
    switch (e->code) {
    case KEY_U: case KEY_UP: case BTN_DPAD_UP:       wb_key(WB_UP); return;
    case KEY_D: case KEY_DOWN: case BTN_DPAD_DOWN:   wb_key(WB_DOWN); return;
    case KEY_L: case KEY_LEFT: case BTN_DPAD_LEFT:   wb_key(WB_LEFT); return;
    case KEY_R: case KEY_RIGHT: case BTN_DPAD_RIGHT: wb_key(WB_RIGHT); return;
    }
    if (e->value != 1) return; /* Never auto-repeat actions. */
    switch (e->code) {
    case KEY_A: case KEY_ENTER: case BTN_A:     wb_key(WB_A); break;
    case KEY_B: case KEY_BACKSPACE: case BTN_B: wb_key(WB_B); break;
    case KEY_S: case BTN_START:                 wb_key(WB_START); break;
    case BTN_MODE: case KEY_Q:                  wb_system_menu(); break;
    case KEY_ESC:                               wb_key(WB_B); break;
    }
}

static void dispatch_buttons(int fd, unsigned down)
{
    static const enum key keys[] = {WB_UP, WB_DOWN, WB_LEFT, WB_RIGHT};
    for (int i = PAD_UP; i <= PAD_RIGHT; i++)
        if (down & (1u << i)) wb_key(keys[i]);
    for (int i = PAD_A; i < PAD_COUNT; i++)
        if (down & (1u << i)) controller_button_down(fd, button_for(fd, i));
}

static void dispatch_pad(int fd, struct gamepad *pad, struct input_event e)
{
    unsigned before = pad_held(pad);
    if (fd == pmhid_fd && e.type == EV_KEY) {
        if (pad_power_pressed(pad, &e)) {
            if (wb_sleeping()) wb_shortcut('I'); /* Wake without forwarding a button. */
            return;
        }
        if (e.code == BTN_TRIGGER) e.code = BTN_A;
        if (e.code == BTN_THUMB) e.code = BTN_B;
    }
    if (!pad->dropped && e.type == EV_ABS && (e.code == ABS_X || e.code == ABS_Y)) {
        if (fd == pmhid_fd) return; /* Fixed SDL compatibility axes. */
        int axis = e.code == ABS_Y;
        int value = pad_normalize(&pad->axis[axis], e.value);
        pad_stick(pad, axis, controller_axis(fd, axis, value));
    } else pad_event(pad, &e);
    dispatch_buttons(fd, pad_held(pad) & ~before);
}

/* Read the optional STM32 stick only while calibrating or after the user
 * demonstrated movement on both axes. Never turn missing data into input. */
static bool raw_axis(const char *path, int *value)
{
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool ok = fscanf(f, "%d", value) == 1 && *value >= 0 && *value <= 65535;
    fclose(f);
    return ok;
}

static void onboard_stick(struct gamepad *pad)
{
    int x, y;
    if (pad->dropped || !controller_needs_raw(pmhid_fd) ||
        !raw_axis("/dev/pmhid-67-joy_x", &x) || !raw_axis("/dev/pmhid-67-joy_y", &y)) {
        controller_raw_lost(pmhid_fd);
        pad->stick = 0;
        return;
    }
    unsigned before = pad_held(pad);
    pad_stick(pad, 0, controller_axis(pmhid_fd, 0, x));
    pad_stick(pad, 1, controller_axis(pmhid_fd, 1, y));
    dispatch_buttons(pmhid_fd, pad_held(pad) & ~before);
}

static bool read_input(struct pollfd *p, int slot)
{
    if (p->revents & (POLLERR | POLLHUP | POLLNVAL)) return false;
    if (!(p->revents & POLLIN)) return true;
    struct input_event events[16];
    ssize_t bytes = read(p->fd, events, sizeof(events));
    if (bytes < 0) return errno == EAGAIN || errno == EINTR;
    if (!bytes || bytes % sizeof(events[0])) return false;
    size_t count = (size_t)bytes / sizeof(events[0]);
    for (size_t i = 0; i < count && !interrupted && !wb_done() && !wb_play_pending(); ++i) {
        if (p->fd == touch_fd) touch_event(&events[i]);
        else if (is_pad[slot]) dispatch_pad(p->fd, &pads[slot], events[i]);
        else dispatch(&events[i]);
    }
    return true;
}

static int run(struct pollfd *inputs, int *count)
{
    uint32_t last = 0, last_stick = 0, last_scan = 0;
    int watch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (watch >= 0 && inotify_add_watch(watch, "/dev/input", IN_CREATE | IN_MOVED_TO | IN_ATTRIB) < 0) {
        close(watch);
        watch = -1;
    }
    /* Catch connections between initial discovery and installing the watch. */
    *count = scan_inputs(inputs, *count);
    int menu = socket(AF_UNIX, SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC, 0);
    if (menu >= 0 && bind(menu, (struct sockaddr *)&menu_addr, sizeof(menu_addr))) {
        close(menu);
        menu = -1;
    }
    while (!interrupted && !wb_done() && !wb_play_pending()) {
        char command;
        if (menu >= 0 && recv(menu, &command, 1, 0) == 1)
            wb_shortcut(command);
        struct timespec ts;
        if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) goto fail;
        uint32_t now = (uint32_t)ts.tv_sec * 1000u + (uint32_t)ts.tv_nsec / 1000000u;
        if (!last) last_scan = now;
        if (last) lv_tick_inc(now - last);
        last = now;
        if (!wb_sleeping() && pmhid_fd >= 0 && now - last_stick >= 50) {
            last_stick = now;
            for (int i = 0; i < *count; ++i)
                if (inputs[i].fd == pmhid_fd) onboard_stick(&pads[i]);
        }
        wb_tick();
        uint32_t delay = lv_timer_handler();
        /* Bound the idle wait for nonblocking serial and CAN reads. */
        int wait = delay > 20 ? 20 : (delay ? (int)delay : 1);
        if (wb_sleeping()) wait = 250;
        else if (appearance_motion()) {
            if (clock_gettime(CLOCK_MONOTONIC,&ts)<0) goto fail;
            uint32_t end=(uint32_t)ts.tv_sec*1000u+(uint32_t)ts.tv_nsec/1000000u;
            wait=motion_wait(lv_tick_get()+end-now,wait);
        }
        inputs[*count] = (struct pollfd){.fd = watch, .events = POLLIN};
        inputs[*count + 1] = (struct pollfd){.fd = menu, .events = POLLIN};
        if (poll(inputs, *count + 2, wait) < 0) {
            if (errno == EINTR) continue;
            goto fail;
        }
        bool rescan = inputs[*count].revents & POLLIN;
        if (rescan) {
            char events[4096];
            while (read(watch, events, sizeof(events)) > 0) {}
        }
        for (int i = *count - 1; i >= 0 && !interrupted && !wb_done() && !wb_play_pending(); --i) {
            if (!read_input(&inputs[i], i)) {
                remove_input(inputs, count, i);
                rescan = true;
            }
        }
        /* A devtmpfs notification can race the first open, or the kernel
         * may lack inotify. Retry independently, including during sleep. */
        if (rescan || now - last_scan >= INPUT_RETRY_MS) {
            *count = scan_inputs(inputs, *count);
            last_scan = now;
        }
        if (!*count) goto fail;
    }
    if (watch >= 0) close(watch);
    if (menu >= 0) close(menu);
    return interrupted ? EXIT_FAILURE : EXIT_SUCCESS;
fail:
    if (watch >= 0) close(watch);
    if (menu >= 0) close(menu);
    return EXIT_FAILURE;
}

static void release_inputs(struct pollfd *inputs, int count)
{
    for (int i = 0; i < count; i++) {
        if (is_pad[i]) controller_detach(inputs[i].fd);
        if (inputs[i].fd >= 0) close(inputs[i].fd);
    }
    pmhid_fd = touch_fd = -1;
    memset(&touch, 0, sizeof(touch));
}

/* Guard the in-game menu with a separate parent. If the UI fails, restore
 * the visible page and resume the original game, even on a UI crash. */
static int game_overlay(struct pollfd *inputs, int count, int game, bool returning)
{
    struct overlay_session session;
    if (overlay_pause(game, &session)) return EXIT_FAILURE;
    struct fb_var_screeninfo resume_crop = {0};
    int fd = open_fb(&resume_crop), result = EXIT_FAILURE;
    size_t row = PANEL_W * sizeof(lv_color_t);
    uint8_t *saved = fd < 0 ? NULL : malloc(row * PANEL_H);
    if (saved) {
        for (int y = 0; y < PANEL_H; ++y)
            memcpy(saved + y * row, visible + y * fix.line_length, row);
        pid_t menu = fork();
        if (!menu) {
            lv_init();
            lv_disp_draw_buf_t buffer;
            lv_disp_drv_t driver;
            lv_disp_draw_buf_init(&buffer, pixels, NULL, PANEL_W * PANEL_H);
            lv_disp_drv_init(&driver);
            driver.direct_mode = 1;
            driver.hor_res = PANEL_W;
            driver.ver_res = PANEL_H;
            driver.draw_buf = &buffer;
            driver.flush_cb = flush;
            if (!lv_disp_drv_register(&driver)) _exit(EXIT_FAILURE);
            if (touch_fd >= 0) wb_enable_touch();
            wb_init();
            wb_game_menu(session.home, session.can_exit, session.reset, session.slots);
            if (returning) wb_shortcut('H');
            alarm(180);
            if (run(inputs, &count) != EXIT_SUCCESS) _exit(EXIT_FAILURE);
            _exit(wb_return_requested() ? 3 : wb_game_action());
        }
        if (menu > 0) {
            int status;
            pid_t rc;
            do {
                if (interrupted) kill(menu, SIGTERM);
                rc = waitpid(menu, &status, 0);
            } while (rc < 0 && errno == EINTR);
            if (rc == menu && WIFEXITED(status)) result = WEXITSTATUS(status);
        }
        for (int y = 0; y < PANEL_H; ++y)
            memcpy(visible + y * fix.line_length, saved + y * row, row);
        free(saved);
    }
    if (fd >= 0) {
        if (resume_crop.xres && ioctl(fd, FBIOPAN_DISPLAY, &resume_crop) < 0)
            perror("workbench: restoring game crop");
        munmap(mapping, fix.smem_len);
        close(fd);
    }
    int action = !interrupted && result >= 10 ? result : 0;
    if (overlay_finish(&session, action, !interrupted && result == 3))
        return EXIT_FAILURE;
    return interrupted || result == EXIT_FAILURE ? EXIT_FAILURE : EXIT_SUCCESS;
}

int main(int argc, char **argv)
{
    bool returning = argc == 2 && !strcmp(argv[1], "--return-menu");
    bool overlay = returning || (argc == 2 && !strcmp(argv[1], "--game-menu"));
    if (argc > 2 || (argc == 2 && !overlay)) {
        fprintf(stderr, "usage: %s [--game-menu|--return-menu]\n", argv[0]);
        return EXIT_FAILURE;
    }
    /* A gesture, battery warning and Menu button may coincide. Only one
     * supervisor may pause the game and own the visible framebuffer. */
    int game = -1;
    if (overlay) {
        game = overlay_target();
        if (game <= 1) return EXIT_FAILURE;
        /* A patched standalone emulator opens the panel from its own
         * menu loop. It must be free to acquire the lock below. */
        if (!returning && overlay_route(game)) return EXIT_SUCCESS;
        int lock = open("/run/t113boy-overlay.lock", O_CREAT | O_CLOEXEC | O_RDWR | O_NOFOLLOW, 0600);
        if (lock < 0 || flock(lock, LOCK_EX | LOCK_NB)) return EXIT_FAILURE;
    }
    struct sigaction sa = {.sa_handler = stop};
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);
    sigaction(SIGUSR1, &sa, NULL);

    int result = EXIT_FAILURE;
    struct pollfd inputs[MAX_INPUTS + 2];
    int count = scan_inputs(inputs, 0);
    if (overlay) {
        if (count) result = game_overlay(inputs, count, game, returning);
    } else if (!count) {
        fprintf(stderr, "workbench: no usable controller\n");
    } else {
        int fd = open_fb(NULL);
        if (fd >= 0) {
            lv_init();
            lv_disp_draw_buf_t buffer;
            lv_disp_drv_t driver;
            lv_disp_draw_buf_init(&buffer, pixels, NULL, PANEL_W * PANEL_H);
            lv_disp_drv_init(&driver);
            driver.direct_mode = 1;
            driver.hor_res = PANEL_W;
            driver.ver_res = PANEL_H;
            driver.draw_buf = &buffer;
            driver.flush_cb = flush;
            if (lv_disp_drv_register(&driver)) {
                render_canvas(pixels, show_motion);
                if (touch_fd >= 0) wb_enable_touch();
                wb_init();
                result = run(inputs, &count);
                while (result == EXIT_SUCCESS && !interrupted && wb_play_pending()) {
                    /* Drop stale input and the fb mapping before starting the
                     * emulator. SDL may pan or reconfigure fb0 while we wait. */
                    lv_refr_now(NULL);
                    if (!handoff()) {
                        /* Let t113boy-session reopen fb0 instead of starting
                         * a game or browser on a hidden page. */
                        result = EXIT_FAILURE;
                        break;
                    }
                    release_inputs(inputs, count);
                    munmap(mapping, fix.smem_len);
                    close(fd);
                    wb_play_selected();
                    count = scan_inputs(inputs, 0);
                    fd = open_fb(NULL);
                    if (fd < 0 || !count || interrupted) {
                        result = EXIT_FAILURE;
                        break;
                    }
                    result = run(inputs, &count);
                }
                if (result == EXIT_SUCCESS && wb_resume_requested()) result = 10; /* t113boy-session */
                if (fd >= 0 && result != EXIT_FAILURE && !handoff()) result = EXIT_FAILURE;
                wb_shutdown();
            }
            if (fd >= 0) {
                munmap(mapping, fix.smem_len);
                close(fd);
            }
        }
    }
    release_inputs(inputs, count);
    return result;
}
