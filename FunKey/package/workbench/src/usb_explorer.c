/* Poll sysfs only while the explorer is visible. Physical USB port names
 * distinguish identical adapters, and devnum changes on a new attachment. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "usb_explorer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { DEVICES = 32, DETAILS = 64, WIDTH = 40, INTERFACES = 16 };

struct device {
    char port[32], vid[5], pid[5], number[6], product[32];
};

struct inventory {
    struct device devices[DEVICES];
    int count, rows;
    bool truncated, unavailable;
    char lines[DETAILS][WIDTH + 1];
};

static struct {
    struct inventory data;
    int selected, first;
    uint32_t last;
    bool details, scheduled;
} explorer;

#define SET(dst, ...) snprintf((dst), sizeof(dst), __VA_ARGS__)

#if defined(WB_PC) && !defined(USB_SYSFS)
static void devices(struct inventory *s)
{
    s->devices[0] = (struct device){"1-1", "0403", "6001", "2", "FTDI serial adapter"};
    s->devices[1] = (struct device){"1-2", "0483", "5740", "3", "Virtual COM port"};
    s->devices[2] = (struct device){"2-1", "046d", "c216", "2", "USB controller"};
    s->count = 3;
}

static void details(struct inventory *s, int index)
{
    static const char *const samples[][7] = {
        {"Maker    FTDI", "Speed    12 Mbit/s", "IF 00    FF  Vendor specific",
         "Driver   ftdi_sio", "Port     /dev/ttyUSB0"},
        {"Maker    STMicroelectronics", "Speed    12 Mbit/s", "IF 00    02  Communications",
         "Driver   cdc_acm", "Port     /dev/ttyACM0", "IF 01    0A  CDC data", "Driver   cdc_acm"},
        {"Maker    Logitech", "Speed    1.5 Mbit/s", "IF 00    03  HID", "Driver   usbhid"}
    };
    SET(s->lines[0], "Product  %.31s", s->devices[index].product);
    s->rows = 1;
    for (int i = 0; i < 7 && samples[index][i]; ++i) {
        SET(s->lines[s->rows], "%s", samples[index][i]);
        ++s->rows;
    }
}
#else
#include <dirent.h>
#include <unistd.h>
#ifndef USB_SYSFS
#define USB_SYSFS "/sys"
#endif
#define BUS USB_SYSFS "/bus/usb/devices"
#define TTY USB_SYSFS "/class/tty"
#ifndef USB_INTERFACE_SEPARATOR
#define USB_INTERFACE_SEPARATOR ':'
#endif

static bool attribute(const char *node, const char *file, char *out, size_t size)
{
    char path[256];
    SET(path, BUS "/%s/%s", node, file);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool ok = fgets(out, (int)size, f) != NULL;
    fclose(f);
    if (!ok) return false;
    out[strcspn(out, "\r\n")] = '\0';
    /* Descriptors come from the peripheral, not a trusted text source. */
    for (char *p = out; *p; ++p)
        if ((unsigned char)*p < 32 || (unsigned char)*p > 126) *p = '?';
    return out[0] != '\0';
}

static bool hex_attr(const char *node, const char *file, unsigned digits, char *out)
{
    char value[16] = {0};
    if (!attribute(node, file, value, sizeof(value)) || strlen(value) != digits ||
        strspn(value, "0123456789ABCDEFabcdef") != digits) return false;
    memcpy(out, value, digits + 1);
    return true;
}

static const char *class_name(const char *code)
{
    switch (strtoul(code, NULL, 16)) {
    case 0x01: return "Audio";
    case 0x02: return "Communications";
    case 0x03: return "HID";
    case 0x06: return "Imaging";
    case 0x07: return "Printer";
    case 0x08: return "Mass storage";
    case 0x09: return "Hub";
    case 0x0a: return "CDC data";
    case 0x0e: return "Video";
    case 0xe0: return "Wireless";
    case 0xff: return "Vendor specific";
    default: return "Other";
    }
}

static int by_port(const void *a, const void *b)
{
    return strcmp(((const struct device *)a)->port, ((const struct device *)b)->port);
}

static void devices(struct inventory *s)
{
    DIR *dir = opendir(BUS);
    if (!dir) { s->unavailable = true; return; }
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        const char *name = entry->d_name;
        /* Ignore controller root hubs (usbN) and interfaces (N-M:C.I). */
        if (!strchr(name, '-') || name[strspn(name, "0123456789.-")] ||
            strlen(name) >= sizeof(s->devices[0].port)) continue;
        if (s->count == DEVICES) { s->truncated = true; break; }
        struct device d = {0};
        if (!hex_attr(name, "idVendor", 4, d.vid) || !hex_attr(name, "idProduct", 4, d.pid))
            continue;
        strcpy(d.port, name);
        attribute(name, "devnum", d.number, sizeof(d.number));
        attribute(name, "product", d.product, sizeof(d.product));
        s->devices[s->count++] = d;
    }
    closedir(dir);
    qsort(s->devices, s->count, sizeof(s->devices[0]), by_port);
}

static bool link_target(const char *path, char *dest, size_t size)
{
    ssize_t n = readlink(path, dest, size);
    if (n <= 0 || (size_t)n >= size) return false;
    dest[n] = 0;
    return true;
}

/* Both ttyUSB and ttyACM class links include the USB interface in their
 * ancestry. Matching the complete component avoids mixing up ports 1 and 10. */
static void serial_ports(struct inventory *s, const char *interface)
{
    DIR *dir = opendir(TTY);
    if (!dir) return;
    char component[64];
    SET(component, "/%.47s/", interface);
    struct dirent *e;
    while (s->rows < DETAILS && (e = readdir(dir))) {
        const char *name = e->d_name;
        if ((strncmp(name, "ttyUSB", 6) && strncmp(name, "ttyACM", 6)) ||
            !name[6] || name[6 + strspn(name + 6, "0123456789")] || strlen(name) >= 24)
            continue;
        char path[128], target[512];
        SET(path, TTY "/%.23s", name);
        if (link_target(path, target, sizeof(target)) && strstr(target, component)) {
            SET(s->lines[s->rows], "Port     /dev/%.23s", name);
            ++s->rows;
        }
    }
    closedir(dir);
}

static int by_name(const void *a, const void *b) { return strcmp(a, b); }

static void details(struct inventory *s, int index)
{
    const struct device *d = &s->devices[index];
    char maker[32] = {0}, speed[16] = {0};
    attribute(d->port, "manufacturer", maker, sizeof(maker));
    attribute(d->port, "speed", speed, sizeof(speed));
    SET(s->lines[0], "Product  %.31s", *d->product ? d->product : "-");
    SET(s->lines[1], "Maker    %.31s", *maker ? maker : "-");
    SET(s->lines[2], "Speed    %s%s", *speed ? speed : "-", *speed ? " Mbit/s" : "");
    s->rows = 3;
    DIR *dir = opendir(BUS);
    if (!dir) { SET(s->lines[3], "Interfaces unavailable"); s->rows++; return; }
    struct dirent *e;
    char names[INTERFACES][48];
    size_t n = strlen(d->port);
    int count = 0;
    bool more = false;
    while ((e = readdir(dir))) {
        const char *name = e->d_name;
        if (strncmp(name, d->port, n) || name[n] != USB_INTERFACE_SEPARATOR ||
            strlen(name) >= sizeof(names[0])) continue;
        if (count == INTERFACES) { more = true; break; }
        strcpy(names[count++], name);
    }
    closedir(dir);
    qsort(names, count, sizeof(names[0]), by_name);
    for (int i = 0; i < count && s->rows + 2 <= DETAILS; ++i) {
        char number[3], code[3], path[128], target[512];
        if (!hex_attr(names[i], "bInterfaceNumber", 2, number) ||
            !hex_attr(names[i], "bInterfaceClass", 2, code)) continue;
        SET(s->lines[s->rows], "IF %s    %s  %s", number, code, class_name(code));
        SET(path, BUS "/%.47s/driver", names[i]);
        const char *driver = "Unbound";
        if (link_target(path, target, sizeof(target))) {
            const char *leaf = strrchr(target, '/');
            driver = leaf ? leaf + 1 : target;
        }
        SET(s->lines[s->rows + 1], "Driver   %.31s", driver);
        s->rows += 2;
        serial_ports(s, names[i]);
    }
    if (s->rows == 3 || more || s->rows >= DETAILS - 1) {
        if (s->rows == DETAILS) --s->rows;
        SET(s->lines[s->rows], "%s", s->rows == 3 ? "No active interfaces" : "Interface list limited");
        ++s->rows;
    }
}
#endif

static int max_offset(void)
{
    return explorer.data.rows > WB_ROWS ? explorer.data.rows - WB_ROWS : 0;
}

static bool refresh(void)
{
    struct inventory next = {0};
    devices(&next);
    const struct device *old = &explorer.data.devices[explorer.selected];
    int selected = 0;
    bool found = false;
    for (int i = 0; i < next.count; ++i) {
        const struct device *d = &next.devices[i];
        if (strcmp(old->port, d->port) || strcmp(old->number, d->number) ||
            strcmp(old->vid, d->vid) || strcmp(old->pid, d->pid)) continue;
        selected = i;
        found = true;
        break;
    }
    if (!found) explorer.details = false;
    if (explorer.details) details(&next, selected);
    if (!memcmp(&explorer.data, &next, sizeof(next))) return false;
    explorer.data = next;
    explorer.selected = selected;
    if (explorer.first > max_offset()) explorer.first = max_offset();
    return true;
}

void usb_explorer_enter(void)
{
    memset(&explorer, 0, sizeof(explorer));
    refresh();
}

void usb_explorer_leave(void) { memset(&explorer, 0, sizeof(explorer)); }
bool usb_explorer_busy(void) { return false; }

bool usb_explorer_tick(uint32_t now_ms)
{
    if (!explorer.scheduled) {
        explorer.scheduled = true;
        explorer.last = now_ms;
        return false;
    }
    if (now_ms - explorer.last < 1500) return false;
    explorer.last = now_ms;
    return refresh();
}

bool usb_explorer_key(enum key key)
{
    if (key == WB_B) {
        if (!explorer.details) return true;
        explorer.details = false;
        explorer.first = 0;
    } else if (key == WB_START || key == WB_A) {
        if (key == WB_A && explorer.data.count) explorer.details = true;
        refresh();
    } else {
        int move = key == WB_DOWN ? 1 : key == WB_UP ? -1 : key == WB_RIGHT ? WB_ROWS : -WB_ROWS;
        int *pos = explorer.details ? &explorer.first : &explorer.selected;
        int end = explorer.details ? max_offset() : explorer.data.count - 1;
        *pos += move;
        if (*pos > end) *pos = end;
        if (*pos < 0) *pos = 0;
    }
    return false;
}

bool usb_explorer_tap(int row)
{
    if (row < 0 || row >= WB_ROWS) return false;
    if (explorer.details) return usb_explorer_key(row < WB_ROWS / 2 ? WB_LEFT : WB_RIGHT);
    int index = explorer.selected / WB_ROWS * WB_ROWS + row;
    if (index >= explorer.data.count) return false;
    explorer.selected = index;
    return usb_explorer_key(WB_A);
}

void usb_explorer_view(struct view *v)
{
    const struct inventory *s = &explorer.data;
    memset(v->lines, 0, sizeof(v->lines));
    v->selected = -1;
    if (explorer.details) {
        const struct device *d = &s->devices[explorer.selected];
        SET(v->title, "USB details");
        SET(v->subtitle, "VID %s   PID %s   USB %s", d->vid, d->pid, d->port);
        for (int i = 0; i < WB_ROWS && explorer.first + i < s->rows; ++i)
            SET(v->lines[i], "%s", s->lines[explorer.first + i]);
        SET(v->hint, "Arrows Scroll     Start Refresh     B Back");
        return;
    }
    SET(v->title, "USB devices");
    SET(v->hint, "A Details     Start Refresh     B Back");
    if (!s->count) {
        SET(v->subtitle, "Auto refresh every 1.5 s");
        SET(v->lines[0], "%s", s->unavailable ? "USB sysfs unavailable" : "No USB peripherals detected");
        return;
    }
    int first = explorer.selected / WB_ROWS * WB_ROWS;
    v->selected = explorer.selected - first;
    SET(v->subtitle, "%d%s connected    %d of %d    VID / PID", s->count,
        s->truncated ? "+" : "", explorer.selected + 1, s->count);
    for (int i = 0; i < WB_ROWS && first + i < s->count; ++i) {
        const struct device *d = &s->devices[first + i];
        SET(v->lines[i], "%s:%s   %.28s", d->vid, d->pid, *d->product ? d->product : d->port);
    }
}
