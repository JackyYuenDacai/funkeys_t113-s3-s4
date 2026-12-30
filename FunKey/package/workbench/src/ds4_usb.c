/* Read only the controller's address. Bluetooth pairing stays with BlueZ.
 * No dependency on udev, no feature writes and no evdev grabs. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "ds4_usb.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>
#ifndef DS4_USB_FIXTURE
#include <dirent.h>
#include <fcntl.h>
#include <linux/hidraw.h>
#include <linux/input.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

static bool attached;
static char cached_id[32], cached_address[18];

bool ds4_usb_attached(void) { return attached; }

static bool supported(unsigned bus, unsigned vendor, unsigned product)
{
    return bus == BUS_USB && vendor == 0x054c &&
           (product == 0x05c4 || product == 0x09cc);
}

/* The HID parent has a new instance suffix after each plug, even when the
 * kernel recycles /dev/hidrawN. Never cache by the device number alone. */
static bool instance(const char *node, char id[32])
{
    char path[80], target[512];
    snprintf(path, sizeof(path), "/sys/class/hidraw/%s/device", node);
    ssize_t n = readlink(path, target, sizeof(target));
    if (n <= 0 || (size_t)n >= sizeof(target)) return false;
    target[n] = 0;
    const char *base = strrchr(target, '/');
    base = base ? base+1 : target;
    unsigned bus, vendor, product, serial;
    char extra;
    if (strlen(base) >= 32 ||
        sscanf(base, "%4x:%4x:%4x.%8x%c", &bus, &vendor, &product, &serial, &extra) != 4 ||
        !supported(bus, vendor, product)) return false;
    strcpy(id, base);
    return true;
}

static bool read_address(int fd, char address[18])
{
    /* Report 0x81 contains six little-endian address bytes. */
    unsigned char report[7] = {0x81};
    if (ioctl(fd, HIDIOCGFEATURE(sizeof(report)), report) != (int)sizeof(report) ||
        report[0] != 0x81) return false;
    unsigned any = 0, all = 255;
    for (int i = 1; i <= 6; ++i) {
        any |= report[i];
        all &= report[i];
    }
    if (!any || all == 255) return false;
    snprintf(address, 18, "%02X:%02X:%02X:%02X:%02X:%02X",
             report[6], report[5], report[4], report[3], report[2], report[1]);
    return true;
}

bool ds4_usb_address(char address[18])
{
    if (!address) return false;
    address[0] = 0;
    DIR *dir = opendir("/sys/class/hidraw");
    if (!dir) return false; /* Do not interpret a scan error as unplug. */
    bool found = false, uncertain = false;
    char selected[18] = "";
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) uncertain = true;
            break;
        }
        const char *node = entry->d_name;
        if (strncmp(node, "hidraw", 6) || !node[6] || strlen(node) > 16 ||
            node[6 + strspn(node+6, "0123456789")]) continue;
        char id[32], path[32], current[18];
        if (!instance(node, id)) continue;
        found = true;
        if (!strcmp(cached_id, id)) {
            strcpy(current, cached_address);
        } else {
            snprintf(path, sizeof(path), "/dev/%.16s", node);
            int fd = open(path, O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
            if (fd < 0) { uncertain = true; break; }
            struct hidraw_devinfo info = {0};
            bool ok = ioctl(fd, HIDIOCGRAWINFO, &info) == 0 &&
                      supported(info.bustype, info.vendor, info.product) &&
                      read_address(fd, current);
            close(fd);
            char after[32];
            if (!ok || !instance(node, after) || strcmp(id, after)) {
                uncertain = true;
                break;
            }
            strcpy(cached_id, id);
            strcpy(cached_address, current);
        }
        if (*selected && strcmp(selected, current)) { uncertain = true; break; }
        strcpy(selected, current);
    }
    closedir(dir);
    attached = found || (uncertain && attached);
    if (!attached || uncertain) cached_id[0] = 0;
    if (uncertain || !*selected) return false;
    strcpy(address, selected);
    return true;
}
