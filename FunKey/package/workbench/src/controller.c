/* Startup profiles are independent of emulator mappings. Touch, keyboard and
 * the default buttons on the editing screen are always available for recovery. */
#include "controller.h"
#include <stdio.h>
#include <string.h>

#define SET(dst, ...) snprintf(dst, sizeof(dst), __VA_ARGS__)
#define FILE_NAME "controllers-v1"
enum { DEVICES = 8, PROFILES = 12, ACTIONS = 4, DEMO = 100 };
enum { CHOOSE, CONFIRM, BACK, START, MENU, CALIBRATE, RESET, APPLY, ROWS };
enum phase { IDLE, CENTER, LEFT, RIGHT, UP, DOWN, RELEASE };
struct axis { int32_t center, negative, positive; };
struct profile {
    uint32_t id;
    uint8_t button[ACTIONS];
    struct axis axis[2];
};
_Static_assert(sizeof(struct profile) == 32, "controller profile format");
struct device {
    int fd;
    uint32_t id;
    char name[32];
    unsigned buttons;
    bool onboard, stick, sampled[2], armed;
    int raw[2];
};

static struct profile profiles[PROFILES];
static struct device devices[DEVICES];
static int count;
static struct {
    bool open, dirty, edited;
    int index, row, remapping;
    uint8_t original[ACTIONS];
    enum phase phase;
    struct profile draft;
    struct axis measure[2];
    char message[46];
} ui;

static const char *const buttons[] = {
    "A", "B", "Start", "Menu", "X", "Y", "L", "R", "Select", "L2", "R2"
};

static struct device *find(int fd)
{
    for (int i = 0; i < count; ++i)
        if (devices[i].fd == fd) return &devices[i];
    return NULL;
}

static struct profile defaults(uint32_t id)
{
    return (struct profile){.id = id, .button = {CTRL_A, CTRL_B, CTRL_START, CTRL_MENU}};
}

static int distance(int a, int b) { return a > b ? a-b : b-a; }

/* A reversed raw axis is valid. Require travel in both directions and reject
 * stationary, noisy or implausible samples instead of dividing by a tiny span. */
static bool valid_axis(const struct axis *a, bool onboard)
{
    int low = onboard ? 0 : -1000, high = onboard ? 65535 : 1000;
    int min_travel = onboard ? 48 : 350;
    return a->negative >= low && a->negative <= high &&
           a->positive >= low && a->positive <= high &&
           a->center >= low && a->center <= high &&
           (a->negative < a->center) != (a->positive < a->center) &&
           distance(a->negative, a->center) >= min_travel &&
           distance(a->positive, a->center) >= min_travel;
}

static bool calibrated(const struct profile *p, bool onboard)
{
    return valid_axis(&p->axis[0], onboard) && valid_axis(&p->axis[1], onboard);
}

static struct profile profile_for(const struct device *dev)
{
    for (int i = 0; i < PROFILES; i++) {
        struct profile p = profiles[i];
        if (p.id != dev->id) continue;
        unsigned used = 0;
        for (int k = 0; k < ACTIONS; ++k) {
            unsigned b = p.button[k];
            /* Start or Menu may be absent on a small external pad. */
            if (b >= CTRL_BUTTONS || (used & (1u << b)) ||
                (b != (unsigned)k && !(dev->buttons & (1u << b))))
                return defaults(dev->id);
            used |= 1u << b;
        }
        if (!calibrated(&p, dev->onboard)) memset(p.axis, 0, sizeof(p.axis));
        return p;
    }
    return defaults(dev->id);
}

static void select_device(int index)
{
    ui.index = index;
    ui.phase = IDLE;
    ui.remapping = -1;
    ui.edited = false;
    ui.row = CHOOSE;
    ui.message[0] = 0;
    ui.dirty = true;
    if (count) ui.draft = profile_for(&devices[index]);
}

void controller_attach(int fd, uint32_t id, const char *name, unsigned keys,
                       bool onboard, bool stick)
{
    if (count >= DEVICES || find(fd)) return;
    struct device *d = &devices[count++];
    *d = (struct device){.fd=fd, .id=id ? id : 1, .buttons=keys,
                         .onboard=onboard, .stick=stick};
    SET(d->name, "%.31s", name);
    for (char *s = d->name; *s; s++)
        if ((unsigned char)*s < 32 || (unsigned char)*s > 126) *s = '?';
    if (ui.open && count == 1) select_device(0);
    ui.dirty = true;
}

void controller_detach(int fd)
{
    struct device *d = find(fd);
    if (!d) return;
    int i = (int)(d - devices);
    *d = devices[--count];
    if (ui.index == i) {
        select_device(0);
        SET(ui.message, "Controller disconnected");
    } else if (ui.index == count) ui.index = i;
    ui.dirty = true;
}

void controller_init(void)
{
    ui.open = false;
#ifdef WB_PC
    controller_attach(DEMO, 1, "Demo controller", (1u << CTRL_SELECT)-1, false, true);
    controller_axis(DEMO, 0, 50);
    controller_axis(DEMO, 1, -30);
#else
    if (wb_settings_read(FILE_NAME, profiles, sizeof(profiles)))
        memset(profiles, 0, sizeof(profiles));
#endif
}

void controller_enter(void)
{
    ui.open = true;
    select_device(0);
}

void controller_leave(void)
{
    ui.open = false;
    ui.phase = IDLE;
}

void controller_button_down(int fd, enum controller_button b)
{
    struct device *dev = find(fd);
    struct profile p = !dev || ui.open ? defaults(0) : profile_for(dev);
    if (p.button[0] == b) wb_key(WB_A);
    if (p.button[1] == b) wb_key(WB_B);
    if (p.button[2] == b) wb_key(WB_START);
    if (p.button[3] == b) wb_system_menu();
}

#ifdef WB_PC
void controller_demo_button(char letter)
{
    const char *keys = "ABSMXYLR";
    const char *key = strchr(keys, letter);
    if (letter && key) controller_button_down(DEMO, (enum controller_button)(key - keys));
}
#endif

bool controller_needs_raw(int fd)
{
    struct device *d = find(fd);
    if (!d || !d->onboard || !d->stick) return false;
    if (ui.open && &devices[ui.index] == d && ui.phase != IDLE) return true;
    struct profile p = profile_for(d);
    return calibrated(&p, true);
}

void controller_raw_lost(int fd)
{
    struct device *d = find(fd);
    if (!d) return;
    if (d->sampled[0] || d->sampled[1]) ui.dirty = true;
    d->armed = d->sampled[0] = d->sampled[1] = false;
}

static bool centered(const struct axis *a, int value)
{
    int delta = distance(a->center, value) * 5;
    return delta <= distance(a->negative, a->center) &&
           delta <= distance(a->positive, a->center);
}

int controller_axis(int fd, int axis, int value)
{
    struct device *d = find(fd);
    if (!d || (unsigned)axis > 1) return 0;
    if (d->onboard ? value < 0 || value > 65535 : value < -1000 || value > 1000) {
        controller_raw_lost(fd);
        return 0;
    }
    if (!d->stick) return d->onboard ? 0 : value;
    if (ui.open && ui.phase != IDLE && d == &devices[ui.index] &&
        (!d->sampled[axis] || d->raw[axis] != value)) ui.dirty = true;
    d->sampled[axis] = true;
    d->raw[axis] = value;
    if (ui.open && d == &devices[ui.index] && ui.phase != IDLE) return 0;
    struct profile p = profile_for(d);
    if (!calibrated(&p, d->onboard)) return d->onboard ? 0 : value;
    /* A card moved to a board without a stick can return fixed zeroes.
     * Wait for a neutral sample after connection or any failed I2C read. */
    if (d->onboard && !d->armed) {
        d->armed = d->sampled[0] && d->sampled[1] &&
            centered(p.axis, d->raw[0]) && centered(p.axis+1, d->raw[1]);
        return 0;
    }
    const struct axis *a = &p.axis[axis];
    int delta = value - a->center;
    bool positive = (a->positive > a->center) == (delta > 0);
    int span = distance(positive ? a->positive : a->negative, a->center);
    int scaled = delta * 1000 / span;
    if (scaled < 0) scaled = -scaled;
    if (scaled > 1000) scaled = 1000;
    return positive ? scaled : -scaled;
}

static void save(void)
{
    /* Preserve recently changed profiles first. Replace matching IDs, or
     * evict the oldest slot when more than twelve pads have been configured. */
    struct profile next[PROFILES] = {ui.draft};
    int n = 1;
    for (int i = 0; i < PROFILES && n < PROFILES; i++)
        if (profiles[i].id && profiles[i].id != ui.draft.id) next[n++] = profiles[i];
#ifndef WB_PC
    if (wb_settings_write(FILE_NAME, next, sizeof(next))) {
        SET(ui.message, "Could not save. Check SD card.");
        return;
    }
#endif
    memcpy(profiles, next, sizeof(profiles));
    devices[ui.index].armed = false;
    ui.remapping = -1;
    ui.edited = false;
#ifdef WB_PC
    SET(ui.message, "Applied for this simulation");
#else
    SET(ui.message, "Saved and applied to Startup");
#endif
}

static void remap(struct device *d, int action, int step)
{
    /* Browsing through occupied buttons swaps just the final selection,
     * without rearranging the other bindings encountered along the way. */
    uint8_t *binding = ui.draft.button;
    if (ui.remapping != action) {
        memcpy(ui.original, binding, sizeof(ui.original));
        ui.remapping = action;
    }
    int original = ui.original[action], b = binding[action], start = b;
    do {
        b = (b + step + CTRL_BUTTONS) % CTRL_BUTTONS;
        if (b != original && !(d->buttons & (1u << b))) continue;
        int k = 0;
        while (k < ACTIONS && ui.original[k] != b) ++k;
        if (k < ACTIONS && k != action && !(d->buttons & (1u << original))) continue;
        if (b == start) break;
        memcpy(binding, ui.original, sizeof(ui.original));
        if (k < ACTIONS) binding[k] = original;
        binding[action] = b;
        struct profile saved = profile_for(d);
        ui.edited = memcmp(&saved, &ui.draft, sizeof(saved)) != 0;
        return;
    } while (b != start);
    SET(ui.message, "No free buttons");
}

static void record_position(struct device *d)
{
    if (!d->sampled[0] || !d->sampled[1]) {
        SET(ui.message, "No stick data. B cancels.");
        return;
    }
    struct axis *a = ui.measure;
    if (ui.phase == CENTER) {
        for (int i = 0; i < 2; ++i) a[i].center = d->raw[i];
    } else if (ui.phase == RELEASE) {
        if (!centered(a, d->raw[0]) || !centered(a+1, d->raw[1])) {
            SET(ui.message, "Release the stick and retry");
            return;
        }
        memcpy(ui.draft.axis, a, sizeof(ui.draft.axis));
        ui.phase = IDLE;
        ui.edited = true;
        ui.row = APPLY;
        SET(ui.message, "Calibrated. Save to use this range.");
        return;
    } else {
        int axis = ui.phase >= UP;
        bool negative = ui.phase == LEFT || ui.phase == UP;
        int value = d->raw[axis];
        if (distance(value, a[axis].center) < (d->onboard ? 48 : 350)) {
            SET(ui.message, "No travel. Hold fully or B to cancel.");
            return;
        }
        if (negative) a[axis].negative = value;
        else {
            a[axis].positive = value;
            if (!valid_axis(&a[axis], d->onboard)) {
                SET(ui.message, "Move to the opposite end and retry");
                return;
            }
        }
    }
    ++ui.phase;
#ifdef WB_PC
    if (d->fd == DEMO) {
        controller_axis(DEMO, 0, 50);
        controller_axis(DEMO, 1, -30);
    }
#endif
}

bool controller_key(enum key key)
{
    ui.message[0] = 0;
    if (!count) return key == WB_B;
    struct device *d = &devices[ui.index];
    if (ui.phase != IDLE) {
        if (key == WB_B) ui.phase = IDLE;
        else if (key == WB_A) record_position(d);
#ifdef WB_PC
        else if (d->fd == DEMO && key <= WB_RIGHT)
            controller_axis(DEMO, key == WB_UP || key == WB_DOWN,
                            key == WB_LEFT || key == WB_UP ? -900 : 900);
#endif
        return false;
    }
    if (key == WB_B) return true;
    if (key == WB_UP || key == WB_DOWN) {
        ui.row = (ui.row + (key == WB_UP ? ROWS - 1 : 1)) % ROWS;
    } else if (key == WB_LEFT || key == WB_RIGHT || key == WB_A) {
        int step = key == WB_LEFT ? -1 : 1;
        if (ui.row == CHOOSE) {
            if (count == 1) SET(ui.message, "Only one controller connected");
            else if (ui.edited) SET(ui.message, "Save first, or B to discard edits");
            else select_device((ui.index + count + step) % count);
        } else if (ui.row <= MENU) {
            remap(d, ui.row - CONFIRM, step);
        } else if (key == WB_A && ui.row == CALIBRATE) {
            ui.remapping = -1;
            if (d->stick) {
#ifdef WB_PC
                if (d->fd == DEMO) {
                    controller_axis(DEMO, 0, 50);
                    controller_axis(DEMO, 1, -30);
                }
#endif
                ui.phase = CENTER;
            }
            else SET(ui.message, "No analog stick on this controller");
        } else if (key == WB_A && ui.row == RESET) {
            ui.remapping = -1;
            ui.draft = defaults(d->id);
            ui.edited = true;
            SET(ui.message, "Defaults ready. Save to apply.");
        } else if (key == WB_A && ui.row == APPLY) save();
    }
    return false;
}

void controller_tap(int row)
{
    if (!count || row < 0 || row >= ROWS) return;
    if (ui.phase != IDLE) {
        if (row == 5) controller_key(WB_A);
        if (row == 6) controller_key(WB_B);
        return;
    }
    ui.row = row;
    controller_key(WB_A);
}

bool controller_tick(void)
{
    bool dirty = ui.dirty;
    ui.dirty = false;
    return dirty;
}

void controller_view(struct view *v)
{
    SET(v->title, "Controllers");
    SET(v->subtitle, "Startup controls");
    SET(v->hint, "B Back");
    v->selected = -1;
    if (!count) {
        SET(v->lines[1], "No gamepads connected");
        SET(v->lines[2], "Connect a USB or Bluetooth gamepad");
        return;
    }
    struct device *d = &devices[ui.index];
    SET(v->subtitle, "Startup controls   /   %d of %d", ui.index+1, count);
    if (ui.phase != IDLE) {
        static const char *const step[] = {
            "", "Release the stick", "Hold the stick fully left", "Hold the stick fully right",
            "Hold the stick fully up", "Hold the stick fully down", "Release the stick again"
        };
        SET(v->title, "Calibrate stick");
        SET(v->subtitle, "%s   /   %d of 6", d->name, ui.phase);
        SET(v->lines[0], "%s", step[ui.phase]);
        SET(v->lines[1], "Center   L   R   U   D   Release");
        static const unsigned column[] = {0, 0, 9, 13, 17, 21, 25};
        v->highlight[1] = (uint64_t)(ui.phase == CENTER ? 63 : ui.phase == RELEASE ? 127 : 1)
            << column[ui.phase];
        if (d->sampled[0] && d->sampled[1])
            SET(v->lines[2], "X   %+6d       Y   %+6d", d->raw[0], d->raw[1]);
        else SET(v->lines[2], "Waiting for stick data");
#ifdef WB_PC
        SET(v->lines[3], "Arrow keys simulate the stick");
#else
        SET(v->lines[3], "Press A while holding each position");
#endif
        SET(v->lines[5], "Record position");
        SET(v->lines[6], "Cancel");
        SET(v->hint, "A Record    B Cancel");
        v->selected = 5;
    } else {
        static const char *const actions[] = {"Confirm", "Back", "Start", "System Menu"};
        struct profile saved = profile_for(d);
        v->selected = ui.row;
        SET(v->lines[CHOOSE], "< %s >", d->name);
        for (int i = 0; i < ACTIONS; i++) {
            int b = ui.draft.button[i];
            SET(v->lines[i+CONFIRM], "%-18s < %s >", actions[i],
                d->buttons & (1u << b) ? buttons[b] : "None");
            if (b != saved.button[i])
                v->highlight[i+CONFIRM] = ((1ULL << strlen(buttons[b])) - 1) << 21;
        }
        SET(v->lines[CALIBRATE], "Calibrate stick    %s",
            !d->stick ? "Unavailable" : calibrated(&ui.draft, d->onboard) ? "Custom" : "Default");
        SET(v->lines[RESET], "Restore defaults");
        SET(v->lines[APPLY], "Save and apply%s", ui.edited ? "   *" : "");
        SET(v->lines[8], "Default buttons work here");
        SET(v->hint, "Left/right Change    A Select    B Back");
    }
    SET(v->lines[9], "%s", ui.message[0] ? ui.message : ui.edited && !ui.phase ?
        "Unsaved changes. B discards them." : "");
}
