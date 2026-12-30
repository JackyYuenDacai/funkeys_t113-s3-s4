/* Build with the target SDL headers, link with -lSDL and run under qemu-arm
 * with the target sysroot. No physical input devices are accessed. */
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <string.h>
#include <SDL.h>

static int input_ioctl(int fd, unsigned long request, void *arg);
#define ioctl input_ioctl
#include "gamepad.h"

static int connected, replaced, opens, closes, no_buttons;
static char pad_name[128] = "Wireless Controller";
static struct input_id pad_id = {.bustype = BUS_BLUETOOTH, .vendor = 0x054c, .product = 0x05c4};

static FILE *input_name(const char *path, const char *mode)
{
    int event;
    char attribute[32];
    static char text[160];
    if (sscanf(path, "/sys/class/input/event%d/device/%31s", &event, attribute) != 2)
        return NULL;
    const char *name = event == 1 ? "audiocodec sunxi Audio Jack" :
        event == 4 ? "Wireless Controller Motion Sensors" :
        event == 5 ? "Sony Interactive Entertainment Wireless Controller Touchpad" :
        event == 7 && connected ? pad_name : NULL;
    if (!name) return NULL;
    if (!strcmp(attribute, "name")) snprintf(text, sizeof(text), "%s\n", name);
    else if (!strcmp(attribute, "id/vendor"))
        snprintf(text, sizeof(text), "%04x\n", event == 1 ? 0 : pad_id.vendor);
    else if (!strcmp(attribute, "id/product"))
        snprintf(text, sizeof(text), "%04x\n", pad_id.product);
    else return NULL;
    return fmemopen(text, strlen(text), mode);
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

static int input_ioctl(int fd, unsigned long request, void *arg)
{
    assert(fd == 42);
    if (request == EVIOCGNAME(127)) {
        strcpy(arg, replaced ? "touch_sub_dev" : pad_name);
        return strlen(arg) + 1;
    }
    if (request == EVIOCGID) {
        *(struct input_id *)arg = replaced ? (struct input_id){0} : pad_id;
        return 0;
    }
    assert(!replaced);
    if (request == EVIOCGBIT(EV_KEY, (KEY_CNT+7)/8)) {
        unsigned char *keys = arg;
        keys[BTN_SOUTH / 8] |= 1u << (BTN_SOUTH % 8);
        if (!no_buttons) keys[BTN_EAST / 8] |= 1u << (BTN_EAST % 8);
        return 0;
    }
    assert(request == EVIOCGABS(ABS_X) || request == EVIOCGABS(ABS_Y));
    return -1;
}

static int pending, press, menu_events;
static int push_event(SDL_Event *event)
{
    assert(event->key.keysym.sym == SDLK_a);
    assert(event->type == (menu_events == 0 ? SDL_KEYDOWN : SDL_KEYUP));
    ++menu_events;
    return 1;
}

static int input_watch(int fd, const char *path, uint32_t mask)
{
    assert(fd == 17 && !strcmp(path, "/dev/input") && (mask & IN_CREATE));
    return 1;
}

static ssize_t input_read(int fd, void *buf, size_t size)
{
    if (fd == 42) {
        if (!connected) return 0;
        if (!press) { errno = EAGAIN; return -1; }
        struct input_event e = {.type = EV_KEY, .code = BTN_SOUTH, .value = 1};
        assert(size >= sizeof(e));
        memcpy(buf, &e, sizeof(e));
        press = 0;
        return sizeof(e);
    }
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
#define SDL_GetTicks() 1200u
#define SDL_PushEvent push_event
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
    input_close(42);
    assert(wireless_pad("Wireless Controller"));
    assert(wireless_pad("T113Boy Wireless Controller"));
    assert(wireless_pad("Sony Computer Entertainment Wireless Controller"));
    assert(wireless_pad("Sony Interactive Entertainment Wireless Controller"));
    assert(wireless_pad("DUALSHOCK 4 Wireless Controller"));
    assert(wireless_pad("Wireless Controller Motion Sensors"));
    assert(!wireless_pad(NULL) && !wireless_pad("Generic Gamepad"));

    /* A nonstandard name must take exactly the same route as a recognized
     * name in SDL enumeration and hotplug. Test both DS4 revisions and the
     * USB wireless adaptor. The motion and touch nodes share their IDs. */
    strcpy(pad_name, "Player's controller");
    const unsigned products[] = {0x05c4, 0x09cc, 0x0ba0};
    for (unsigned i = 0; i < sizeof(products)/sizeof(products[0]); ++i) {
        pad_id.product = products[i];
        pad_id.bustype = i ? BUS_USB : BUS_BLUETOOTH;
        assert(wireless_pad(pad_name));
        assert(open_pad(&pad) == 42);
        input_close(42);
    }
    no_buttons = 1;
    assert(open_pad(&pad) < 0 && opens == closes);
    no_buttons = 0;
    int before = opens;
    pad_id.product = 0x0ce6; /* Other Sony controllers stay with SDL. */
    assert(!wireless_pad(pad_name) && open_pad(&pad) < 0 && opens == before);
    pad_id.product = 0x05c4;
    pad_id.vendor = 0x1234;
    assert(!wireless_pad(pad_name) && open_pad(&pad) < 0 && opens == before);
    strcpy(pad_name, "Wireless Controller"); /* Preserve legacy name matching. */
    assert(wireless_pad(pad_name) && open_pad(&pad) == 42);
    input_close(42);

    /* Changing controller names between connections must
     * not leave held menu keys behind or double-submit a selection. */
    strcpy(pad_name, "Pocket 74 DS4");
    assert(wireless_pad(pad_name));
    pending = press = 1;
    t113_pad_menu();
    t113_pad_menu();
    assert(menu_events == 1);
    connected = 0;
    t113_pad_menu();
    assert(menu_events == 2 && opens == closes);
    strcpy(pad_name, "T113Boy Wireless Controller");
    pad_id.vendor = 0x054c;
    pad_id.bustype = BUS_USB;
    pending = press = connected = 1;
    assert(read_pad(0) == (1u << PAD_A));
    connected = 0;
    assert(!read_pad(0) && opens == closes && menu_events == 2);
    return 0;
}
