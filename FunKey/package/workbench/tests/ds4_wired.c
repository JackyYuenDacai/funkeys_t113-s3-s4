#undef NDEBUG
#define _GNU_SOURCE
#include <sys/ioctl.h>
#include <stdarg.h>
static int test_ioctl(int fd, unsigned long request, ...);
#define ioctl test_ioctl
#define WIRED_STATUS "/dev/null/t113-ds4-wired.test"
#define main wired_main
#include "../src/ds4_wired.c"
#undef main
#undef ioctl
#include <assert.h>
#include <stdlib.h>

static int usb;
static unsigned claims, detaches, reads, releases, reconnects;
static unsigned controls, clears;
static int interrupt_result = -ETIMEDOUT, control_result = -ETIMEDOUT;
static uint8_t packet[64] = {1,128,128,128,128,8};

static int test_ioctl(int fd, unsigned long request, ...)
{
    assert(fd == usb);
    va_list ap;
    va_start(ap, request);
    int status = 0;
    switch (request) {
    case USBDEVFS_CLAIMINTERFACE:
        assert(*va_arg(ap, unsigned *) == 0);
        claims++;
        break;
    case USBDEVFS_DISCONNECT_CLAIM: {
        struct usbdevfs_disconnect_claim *arg = va_arg(ap, struct usbdevfs_disconnect_claim *);
        assert(arg->interface == 0 && arg->flags == USBDEVFS_DISCONNECT_CLAIM_IF_DRIVER);
        assert(!strcmp(arg->driver, "usbhid"));
        detaches++;
        break;
    }
    case USBDEVFS_BULK: {
        struct usbdevfs_bulktransfer *arg = va_arg(ap, struct usbdevfs_bulktransfer *);
        assert(arg->ep == 0x81 && arg->len == 64);
        assert(arg->timeout == 100 || arg->timeout == 6);
        ++reads;
        status = interrupt_result;
        if (status > 0) memcpy(arg->data, packet, status);
        break;
    }
    case USBDEVFS_CONTROL: {
        struct usbdevfs_ctrltransfer *arg = va_arg(ap, struct usbdevfs_ctrltransfer *);
        assert(arg->bRequestType == 0xa1 && arg->bRequest == 1 && !arg->wIndex);
        assert(arg->wValue == 0x0101 && arg->wLength == 64 && arg->timeout == 50);
        ++controls;
        status = control_result;
        if (status > 0) {
            memcpy(arg->data, packet, status);
            ((uint8_t *)arg->data)[5] = 2; /* right */
        }
        break;
    }
    case USBDEVFS_CLEAR_HALT:
        assert(*va_arg(ap, unsigned *) == 0x81);
        ++clears;
        break;
    case USBDEVFS_RELEASEINTERFACE:
        assert(*va_arg(ap, unsigned *) == 0);
        releases++;
        break;
    case USBDEVFS_IOCTL: {
        struct usbdevfs_ioctl *arg = va_arg(ap, struct usbdevfs_ioctl *);
        assert(arg->ifno == 0 && arg->ioctl_code == USBDEVFS_CONNECT);
        reconnects++;
        break;
    }
    default:
        assert(0);
    }
    va_end(ap);
    if (status < 0) { errno = -status; return -1; }
    return status;
}

static void sessions(void)
{
    usb = open("/dev/null", O_RDONLY);
    assert(usb >= 0);
    assert(!acquire(usb, SKIP, SKIP));
    assert(!acquire(usb, NO_USB_DRIVER, SKIP));
    assert(!acquire(usb, NO_HID_DRIVER, NO_USB_DRIVER));
    assert(!acquire(usb, NO_USB_DRIVER, NO_HID_DRIVER));
    assert(!claims && !detaches);
    assert(acquire(usb, NO_USB_DRIVER, NO_USB_DRIVER));
    run_controller(usb, NO_USB_DRIVER);
    assert(claims == 1 && !detaches && reads == RETRY_LIMIT && releases == 1 && !reconnects);
    assert(controls == RETRY_LIMIT - 2);
    reads = 0;
    interrupt_result = -ENODEV;
    usb = open("/dev/null", O_RDONLY);
    assert(usb >= 0);
    assert(acquire(usb, NO_HID_DRIVER, NO_HID_DRIVER));
    run_controller(usb, NO_HID_DRIVER);
    assert(claims == 1 && detaches == 1 && reads == 1 && releases == 2 && reconnects == 1);
}

static void recovery(void)
{
    struct stream s = {0};
    struct pad_state pad;
    controls = 0;
    interrupt_result = 64;
    /* Neutral input with an advancing six-bit counter is a healthy stream. */
    for (unsigned i = 0; i < 500; ++i) {
        packet[7] = i << 2;
        assert(next_report(usb, &s, &pad) && !s.polling && !pad.keys);
    }
    assert(s.reports == 500 && !controls);
    interrupt_result = -EINTR;
    assert(!next_report(usb, &s, &pad) && !s.failures);
    interrupt_result = -EPIPE;
    assert(!next_report(usb, &s, &pad) && clears == 1);
    interrupt_result = -ETIME;
    assert(!next_report(usb, &s, &pad));
    interrupt_result = -ETIMEDOUT;
    control_result = 64;
    for (int i = 0; i < 32; ++i) {
        packet[10]++;
        assert(next_report(usb, &s, &pad) && s.polling && !s.failures && pad.axis[6] == 1);
    }
    assert(controls == 32 && s.fallback == controls);
    interrupt_result = 64;
    assert(next_report(usb, &s, &pad) && !s.polling && !pad.axis[6]);
    /* Frozen interrupt packets must not supersede a fresh control report. */
    for (int i = 0; i < 63; ++i) assert(next_report(usb, &s, &pad) && !s.polling);
    assert(!next_report(usb, &s, &pad));
    assert(!next_report(usb, &s, &pad));
    assert(next_report(usb, &s, &pad) && s.polling && pad.axis[6] == 1);
    assert(next_report(usb, &s, &pad) && s.polling && pad.axis[6] == 1);
    packet[7] += 4;
    assert(next_report(usb, &s, &pad) && !s.polling && !pad.axis[6]);
    interrupt_result = -ENODEV;
    assert(!next_report(usb, &s, &pad) && s.failures == RETRY_LIMIT);
}

static void reports(void)
{
    /* First twelve bytes captured from the connected T113Boy 0402 at rest. */
    uint8_t data[64] = {1, 128, 128, 128, 128, 8, 0, 0, 0, 0, 0x44, 0xcd};
    struct pad_state idle, pad;
    struct input_event out[COUNT(buttons) + COUNT(axes) + 1];
    assert(!decode(data, 0, &idle) && !decode(data, 9, &idle));
    data[0] = 0x11;
    assert(!decode(data, sizeof(data), &idle));
    data[0] = 1;
    assert(decode(data, sizeof(data), &idle));
    assert(!idle.keys && !idle.axis[6] && !idle.axis[7]);
    assert(changes(NULL, &idle, out) == COUNT(out));
    assert(out[COUNT(out)-1].type == EV_SYN);
    const unsigned codes[] = {BTN_WEST, BTN_SOUTH, BTN_EAST, BTN_NORTH, BTN_TL,
        BTN_TR, BTN_TL2, BTN_TR2, BTN_SELECT, BTN_START, BTN_THUMBL, BTN_THUMBR, BTN_MODE};
    for (unsigned i = 0; i < COUNT(codes); i++) {
        data[5] = 8 | ((1u << i) << 4);
        data[6] = (1u << i) >> 4;
        data[7] = (1u << i) >> 12;
        assert(decode(data, sizeof(data), &pad));
        assert(changes(&idle, &pad, out) == 2);
        assert(out[0].type == EV_KEY && out[0].code == codes[i] && out[0].value == 1);
        assert(out[1].type == EV_SYN && out[1].code == SYN_REPORT);
        assert(changes(&pad, &idle, out) == 2 && !out[0].value);
    }
    data[5] = 8;
    data[6] = 0;
    data[7] = 0xfc; /* DS4 frame counter */
    assert(decode(data, sizeof(data), &pad) && !changes(&idle, &pad, out));
    data[1] = 255; data[2] = 0; data[3] = 1; data[4] = 240;
    data[5] = 7; data[8] = 30; data[9] = 255;
    assert(decode(data, sizeof(data), &pad));
    unsigned code[] = {ABS_X, ABS_Y, ABS_RX, ABS_RY, ABS_Z, ABS_RZ, ABS_HAT0X, ABS_HAT0Y};
    int value[] = {255, 0, 1, 240, 30, 255, -1, -1};
    assert(changes(&idle, &pad, out) == COUNT(code)+1);
    for (unsigned i = 0; i < COUNT(code); i++)
        assert(out[i].type == EV_ABS && out[i].code == code[i] && out[i].value == value[i]);
    data[5] = 3;
    assert(decode(data, sizeof(data), &pad) && pad.axis[6] == 1 && pad.axis[7] == 1);
    data[5] = 15;
    assert(decode(data, sizeof(data), &pad) && !pad.axis[6] && !pad.axis[7]);
}

static void put(int fd, const char *name, const char *value)
{
    int file = openat(fd, name, O_CREAT|O_WRONLY|O_TRUNC, 0600);
    assert(file >= 0);
    assert(write(file, value, strlen(value)) == (ssize_t)strlen(value));
    close(file);
}

static void probe(void)
{
    char path[] = "/tmp/t113-ds4-wired-XXXXXX";
    assert(mkdtemp(path));
    int fd = open(path, O_DIRECTORY|O_RDONLY);
    assert(fd >= 0);
    const char *names[] = {"idVendor", "idProduct", "bcdDevice", "manufacturer", "product",
        "bInterfaceNumber", "bInterfaceClass", "ep_81/bmAttributes", "ep_01/bmAttributes",
        "ep_81/wMaxPacketSize"};
    const char *values[] = {"054c\n", "05c4\n", "0402\n", "T113Boy\n", "Wireless Controller\n",
        "00\n", "03\n", "03\n", "03\n", "0040\n"};
    assert(!mkdirat(fd, "ep_81", 0700));
    assert(!mkdirat(fd, "ep_01", 0700));
    for (unsigned i = 0; i < COUNT(names); i++) put(fd, names[i], values[i]);
    assert(!symlinkat("../../drivers/usbhid", fd, "driver"));
    assert(!eligible(fd, fd)); /* usbhid still probing */
    const char *hid = "0003:054C:05C4.0001";
    assert(!mkdirat(fd, hid, 0700));
    int child = openat(fd, hid, O_DIRECTORY|O_RDONLY);
    assert(child >= 0 && eligible(fd, fd) == NO_HID_DRIVER);
    for (unsigned i = 0; i < COUNT(names); i++) {
        put(fd, names[i], "other\n");
        assert(!eligible(fd, fd));
        put(fd, names[i], values[i]);
    }
    assert(!symlinkat("sony", child, "driver"));
    assert(!eligible(fd, fd));
    assert(!unlinkat(child, "driver", 0));
    assert(!mkdirat(child, "input", 0700));
    assert(!eligible(fd, fd));
    assert(!unlinkat(child, "input", AT_REMOVEDIR));
    assert(!mkdirat(child, "hidraw", 0700));
    assert(!eligible(fd, fd));
    assert(!unlinkat(child, "hidraw", AT_REMOVEDIR));
    assert(eligible(fd, fd));
    assert(!unlinkat(fd, "driver", 0));
    assert(!eligible(fd, fd));
    assert(!symlinkat("../../drivers/usbfs", fd, "driver"));
    assert(!eligible(fd, fd));
    assert(!unlinkat(fd, "driver", 0));
    close(child);
    assert(!unlinkat(fd, hid, AT_REMOVEDIR));
    assert(eligible(fd, fd) == NO_USB_DRIVER);
    assert(!mkdirat(fd, "input", 0700));
    assert(!eligible(fd, fd));
    assert(!unlinkat(fd, "input", AT_REMOVEDIR));
    assert(!mkdirat(fd, "0003:1234:5678.0002", 0700));
    assert(!eligible(fd, fd));
    assert(!unlinkat(fd, "0003:1234:5678.0002", AT_REMOVEDIR));
    assert(!symlinkat("../../drivers/usbfs", fd, "driver"));
    assert(!eligible(fd, fd));
    assert(!unlinkat(fd, "driver", 0));
    for (unsigned i = 0; i < COUNT(names); i++) {
        put(fd, names[i], "other\n");
        assert(!eligible(fd, fd));
        put(fd, names[i], values[i]);
    }
    for (unsigned i = 0; i < COUNT(names); i++) assert(!unlinkat(fd, names[i], 0));
    assert(!unlinkat(fd, "ep_81", AT_REMOVEDIR));
    assert(!unlinkat(fd, "ep_01", AT_REMOVEDIR));
    close(fd);
    assert(!rmdir(path));
}

int main(void)
{
    reports();
    probe();
    sessions();
    recovery();
    return 0;
}
