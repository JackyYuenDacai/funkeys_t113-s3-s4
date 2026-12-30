/* USB input fallback for the T113Boy 0402 firmware. Leave a working HID
 * driver alone, even if it uses the same vendor and product IDs. */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/uinput.h>
#include <linux/usbdevice_fs.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

#define USB_ROOT "/sys/bus/usb/devices"
#define HID_PREFIX "0003:054C:05C4."
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static volatile sig_atomic_t stop;

static void terminate(int signo)
{
    (void)signo;
    stop = 1;
}

static const unsigned buttons[] = {
    BTN_WEST, BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_TL, BTN_TR, BTN_TL2,
    BTN_TR2, BTN_SELECT, BTN_START, BTN_THUMBL, BTN_THUMBR, BTN_MODE
};
static const unsigned axes[] = {
    ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y
};

struct pad_state {
    unsigned keys;
    int axis[COUNT(axes)];
};

static bool decode(const uint8_t *data, size_t len, struct pad_state *pad)
{
    static const int hat[9][2] = {
        {0,-1}, {1,-1}, {1,0}, {1,1}, {0,1}, {-1,1}, {-1,0}, {-1,-1}, {0,0}
    };
    if (len < 10 || data[0] != 1) return false;
    unsigned d = data[5] & 15;
    if (d > 8) d = 8;
    *pad = (struct pad_state){
        .keys = (data[5] >> 4) | (data[6] << 4) | ((data[7] & 1) << 12),
        .axis = {data[1], data[2], data[3], data[4], data[8], data[9], hat[d][0], hat[d][1]}
    };
    return true;
}

static int make_gamepad(void)
{
    struct uinput_user_dev dev = {
        /* Match the SDL filter in earlier T113Boy PicoArch releases too. */
        .name = "Wireless Controller",
        .id = {.bustype = BUS_USB, .vendor = 0x054c, .product = 0x05c4, .version = 0x0402}
    };
    int fd = open("/dev/uinput", O_WRONLY|O_CLOEXEC|O_NONBLOCK);
    if (fd < 0) return -1;
    if (ioctl(fd, UI_SET_EVBIT, EV_KEY) || ioctl(fd, UI_SET_EVBIT, EV_ABS)) goto fail;
    for (unsigned i = 0; i < COUNT(buttons); i++)
        if (ioctl(fd, UI_SET_KEYBIT, buttons[i])) goto fail;
    for (unsigned i = 0; i < COUNT(axes); i++) {
        unsigned code = axes[i];
        if (ioctl(fd, UI_SET_ABSBIT, code)) goto fail;
        bool hat = code == ABS_HAT0X || code == ABS_HAT0Y;
        dev.absmin[code] = hat ? -1 : 0;
        dev.absmax[code] = hat ? 1 : 255;
        if (i < 4) dev.absflat[code] = 8;
    }
    if (write(fd, &dev, sizeof(dev)) != sizeof(dev) || ioctl(fd, UI_DEV_CREATE)) goto fail;
    return fd;
fail:
    close(fd);
    return -1;
}

static size_t changes(const struct pad_state *prev, const struct pad_state *pad,
                      struct input_event *out)
{
    size_t n = 0;
    for (unsigned i = 0; i < COUNT(buttons); i++) {
        if (prev && !((pad->keys ^ prev->keys) & (1u << i))) continue;
        out[n++] = (struct input_event){.type = EV_KEY, .code = buttons[i],
                                        .value = (pad->keys >> i) & 1};
    }
    for (unsigned i = 0; i < COUNT(axes); i++) {
        if (prev && pad->axis[i] == prev->axis[i]) continue;
        out[n++] = (struct input_event){.type = EV_ABS, .code = axes[i], .value = pad->axis[i]};
    }
    if (n) out[n++] = (struct input_event){.type = EV_SYN, .code = SYN_REPORT};
    return n;
}

static bool attr(int fd, const char *name, const char *expected)
{
    char value[64];
    int file = openat(fd, name, O_RDONLY|O_CLOEXEC);
    if (file < 0) return false;
    ssize_t n = read(file, value, sizeof(value));
    close(file);
    if (n <= 0 || n == sizeof(value)) return false;
    if (value[n-1] == '\n') n--;
    return (size_t)n == strlen(expected) && !memcmp(value, expected, n);
}

static bool missing(int fd, const char *name)
{
    struct stat st;
    return fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) < 0 && errno == ENOENT;
}

enum probe_state { SKIP, NO_USB_DRIVER, NO_HID_DRIVER };

/* usbhid can fail before creating a HID child, or the Sony HID probe
 * can fail later. Never disconnect usbhid while it is still probing. */
static enum probe_state failed_probe(int iface)
{
    char target[256];
    ssize_t len = readlinkat(iface, "driver", target, sizeof(target));
    bool unbound = len < 0 && errno == ENOENT;
    if (!unbound) {
        if (len <= 0 || len >= (ssize_t)sizeof(target)) return SKIP;
        target[len] = 0;
        const char *base = strrchr(target, '/');
        if (!base || strcmp(base + 1, "usbhid")) return SKIP;
    }
    if (!missing(iface, "input") || !missing(iface, "hidraw")) return SKIP;

    int fd = openat(iface, ".", O_RDONLY|O_DIRECTORY|O_CLOEXEC);
    if (fd < 0) return SKIP;
    DIR *dir = fdopendir(fd);
    if (!dir) { close(fd); return SKIP; }
    enum probe_state state = unbound ? NO_USB_DRIVER : SKIP;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) state = SKIP;
            break;
        }
        if (strncmp(entry->d_name, "0003:", 5)) continue;
        if (state != SKIP || strncmp(entry->d_name, HID_PREFIX, strlen(HID_PREFIX))) {
            state = SKIP;
            break;
        }
        int hid = openat(iface, entry->d_name, O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
        if (hid < 0) break;
        if (missing(hid, "driver") && missing(hid, "input") && missing(hid, "hidraw"))
            state = NO_HID_DRIVER;
        close(hid);
        if (state == SKIP) break;
    }
    closedir(dir);
    return state;
}

static enum probe_state eligible(int device, int iface)
{
    if (!attr(device, "idVendor", "054c") || !attr(device, "idProduct", "05c4") ||
        !attr(device, "bcdDevice", "0402") || !attr(device, "manufacturer", "T113Boy") ||
        !attr(device, "product", "Wireless Controller") ||
        !attr(iface, "bInterfaceNumber", "00") || !attr(iface, "bInterfaceClass", "03") ||
        !attr(iface, "ep_81/bmAttributes", "03") || !attr(iface, "ep_01/bmAttributes", "03") ||
        !attr(iface, "ep_81/wMaxPacketSize", "0040")) return SKIP;
    return failed_probe(iface);
}

static unsigned number(int fd, const char *name)
{
    char value[8];
    int file = openat(fd, name, O_RDONLY|O_CLOEXEC);
    if (file < 0) return 0;
    ssize_t n = read(file, value, sizeof(value)-1);
    close(file);
    if (n <= 0) return 0;
    value[n] = 0;
    unsigned num;
    return sscanf(value, "%u", &num) == 1 ? num : 0;
}

static bool acquire(int fd, enum probe_state before, enum probe_state after)
{
    if (before != after || before == SKIP) return false;
    if (before == NO_USB_DRIVER) {
        /* A concurrent driver bind makes this fail without detaching it. */
        unsigned iface = 0;
        return !ioctl(fd, USBDEVFS_CLAIMINTERFACE, &iface);
    }
    struct usbdevfs_disconnect_claim request = {
        .interface = 0, .flags = USBDEVFS_DISCONNECT_CLAIM_IF_DRIVER, .driver = "usbhid"
    };
    return !ioctl(fd, USBDEVFS_DISCONNECT_CLAIM, &request);
}

static int claim(int device, int iface, enum probe_state state)
{
    unsigned bus = number(device, "busnum"), address = number(device, "devnum");
    if (!bus || bus > 999 || !address || address > 127) return -1;
    char path[64];
    snprintf(path, sizeof(path), "/dev/bus/usb/%03u/%03u", bus, address);
    int fd = open(path, O_RDWR|O_CLOEXEC|O_NOFOLLOW);
    if (fd < 0) return -1;
    struct stat st;
    /* Keep both sysfs directories open through the grace period so a
     * replacement on the same port cannot inherit the old decision. */
    sleep(2);
    if (stop || fstat(fd, &st) || !S_ISCHR(st.st_mode) ||
        st.st_rdev != makedev(189, (bus-1)*128 + address-1) ||
        !acquire(fd, state, eligible(device, iface))) {
        close(fd);
        return -1;
    }
    return fd;
}

static int find_controller(enum probe_state *claimed)
{
    DIR *dir = opendir(USB_ROOT);
    if (!dir) return -1;
    struct dirent *entry;
    int fd = -1;
    while (!stop && (entry = readdir(dir))) {
        const char *port = entry->d_name;
        if (!strchr(port, '-') || strspn(port, "0123456789.-") != strlen(port)) continue;
        int device = openat(dirfd(dir), port, O_RDONLY|O_DIRECTORY|O_CLOEXEC);
        if (device < 0) continue;
        char name[64];
        int n = snprintf(name, sizeof(name), "%s:1.0", port);
        if (n > 0 && (size_t)n < sizeof(name)) {
            int iface = openat(device, name, O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW);
            if (iface >= 0) {
                enum probe_state state = eligible(device, iface);
                if (state != SKIP) {
                    fd = claim(device, iface, state);
                    if (fd >= 0) *claimed = state;
                }
                close(iface);
            }
        }
        close(device);
        if (fd >= 0) break;
    }
    closedir(dir);
    return fd;
}

/* Pocket 74 sends a report every 4 ms even at rest. An idle pad advances
 * its frame number and timestamp. A stopped interrupt pipe does not.
 * Its HID control endpoint can supply the same report independently. */
enum { RETRY_LIMIT = 16 };
struct history {
    unsigned duplicates;
    uint8_t last[12];
    bool have_last;
};

struct stream {
    unsigned reports, updates, fallback, errors, failures;
    bool polling;
    struct history interrupt, control;
};

static bool fresh(struct history *s, const uint8_t *data, int n)
{
    if (n < (int)sizeof(s->last) || data[0] != 1) return false;
    if (s->have_last && !memcmp(s->last, data, sizeof(s->last)))
        return ++s->duplicates < 64;
    memcpy(s->last, data, sizeof(s->last));
    s->have_last = true;
    s->duplicates = 0;
    return true;
}

static bool next_report(int usb, struct stream *s, struct pad_state *pad)
{
    uint8_t data[64];
    struct usbdevfs_bulktransfer input = {
        .ep = 0x81, .len = sizeof(data), .timeout = s->polling ? 6 : 100, .data = data
    };
    int n = ioctl(usb, USBDEVFS_BULK, &input);
    if (n < 0 && (errno == EINTR || stop)) return false;
    if (n < 0 && (errno == ENODEV || errno == ESHUTDOWN)) {
        s->failures = RETRY_LIMIT;
        return false;
    }
    if (fresh(&s->interrupt, data, n) && decode(data, n, pad)) {
        s->polling = false;
        s->failures = 0;
        ++s->reports;
        return true;
    }
    if (n < 0 && errno == EPIPE) {
        unsigned ep = 0x81;
        ioctl(usb, USBDEVFS_CLEAR_HALT, &ep);
    }
    ++s->errors;
    ++s->failures;
    if (!s->polling && s->failures < 3) {
        if (n >= 0 || errno != ETIMEDOUT) usleep(4000);
        return false;
    }
    /* GET_REPORT(Input, 1) on the claimed DIY interface only. Keep the
     * existing evdev node and return to interrupt IN as soon as possible. */
    struct usbdevfs_ctrltransfer request = {
        .bRequestType = 0xa1, .bRequest = 1, .wValue = 0x0101, .wIndex = 0,
        .wLength = sizeof(data), .timeout = 50, .data = data
    };
    n = ioctl(usb, USBDEVFS_CONTROL, &request);
    if (fresh(&s->control, data, n) && decode(data, n, pad)) {
        s->failures = 0;
        s->polling = true;
        ++s->fallback;
        usleep(4000);
        return true;
    }
    if (n < 0 && (errno == ENODEV || errno == ESHUTDOWN)) s->failures = RETRY_LIMIT;
    usleep(20000);
    return false;
}

#ifndef WIRED_STATUS
#define WIRED_STATUS "/run/t113-ds4-wired.status"
#endif

/* Publish aggregate counters only. No button history or storage writes. */
static void status(const struct stream *s)
{
    int fd = open(WIRED_STATUS ".new", O_CREAT|O_WRONLY|O_TRUNC|O_NOFOLLOW|O_CLOEXEC, 0600);
    if (fd < 0) return;
    int rc = dprintf(fd, "USB %s reports=%u fallback=%u changes=%u errors=%u\n",
                     s->polling ? "control" : "interrupt", s->reports,
                     s->fallback, s->updates, s->errors);
    if (!close(fd) && rc > 0 && !rename(WIRED_STATUS ".new", WIRED_STATUS)) return;
    unlink(WIRED_STATUS ".new");
}

static void run_controller(int usb, enum probe_state claimed)
{
    int gamepad = -1;
    struct pad_state prev, pad;
    struct stream s = {0};
    struct timespec now = {0};
    time_t last = -1;
    while (!stop && s.failures < RETRY_LIMIT) {
        if (!next_report(usb, &s, &pad)) continue;
        bool first = gamepad < 0;
        if (first) {
            gamepad = make_gamepad();
            if (gamepad < 0) { perror("t113-ds4-wired: uinput"); break; }
        }
        struct input_event events[COUNT(buttons) + COUNT(axes) + 1];
        size_t bytes = changes(first ? NULL : &prev, &pad, events) * sizeof(*events);
        if (bytes) {
            ssize_t rc;
            do rc = write(gamepad, events, bytes);
            while (rc < 0 && errno == EINTR && !stop);
            if (rc != (ssize_t)bytes) break;
            if (!first) ++s.updates;
        }
        prev = pad;
        if (!clock_gettime(CLOCK_MONOTONIC, &now) && now.tv_sec != last) {
            last = now.tv_sec;
            status(&s);
        }
    }
    unlink(WIRED_STATUS);
    if (gamepad >= 0) {
        ioctl(gamepad, UI_DEV_DESTROY);
        close(gamepad);
    }
    unsigned iface = 0;
    struct usbdevfs_ioctl reconnect = {.ifno = 0, .ioctl_code = USBDEVFS_CONNECT};
    if (!ioctl(usb, USBDEVFS_RELEASEINTERFACE, &iface) && claimed == NO_HID_DRIVER)
        ioctl(usb, USBDEVFS_IOCTL, &reconnect);
    close(usb);
}

int main(void)
{
    struct sigaction action = {.sa_handler = terminate};
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGHUP, &action, NULL);
    while (!stop) {
        enum probe_state claimed = SKIP;
        int usb = find_controller(&claimed);
        if (usb >= 0) run_controller(usb, claimed);
        if (!stop) sleep(1);
    }
    return 0;
}
