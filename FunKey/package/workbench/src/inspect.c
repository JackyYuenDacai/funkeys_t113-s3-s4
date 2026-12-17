/* Snapshot only. Never probe a bus, claim a line or change display mode. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "wb.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/gpio.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/klog.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysinfo.h>
#include <sys/utsname.h>
#include <unistd.h>

#define I2C_DEVICES "/sys/bus/i2c/devices"
#define DT "/sys/firmware/devicetree/base"
#define DISP DT "/soc@3000000/disp@5000000"

struct output {
    char (*lines)[WB_COLS];
    int used, cap;
};

static void __attribute__((format(printf, 2, 3)))
row(struct output *o, const char *fmt, ...)
{
    if (o->used >= o->cap)
        return;
    char *s = o->lines[o->used++];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s, WB_COLS, fmt, ap);
    va_end(ap);
    for (; *s; ++s)
        if ((unsigned char)*s < 32 || (unsigned char)*s > 126)
            *s = '?';
}

static ssize_t read_file(const char *path, void *buf, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, size);
    close(fd);
    return n;
}

static int read_text(const char *path, char *buf, size_t size)
{
    ssize_t n = read_file(path, buf, size - 1);
    buf[n > 0 ? n : 0] = 0;
    buf[strcspn(buf, "\r\n")] = 0;
    return buf[0] != 0;
}

static void i2c_info(struct output *o)
{
    DIR *d = opendir(I2C_DEVICES);
    if (!d) {
        row(o, "I2C sysfs unavailable");
        return;
    }
    struct dirent *e;
    while (o->used < o->cap && (e = readdir(d))) {
        unsigned bus, address;
        char tail, path[384], name[64], link[256];
        int adapter = sscanf(e->d_name, "i2c-%u%c", &bus, &tail) == 1;
        if (!adapter && sscanf(e->d_name, "%u-%x%c", &bus, &address, &tail) != 2)
            continue;
        snprintf(path, sizeof(path), I2C_DEVICES "/%s/name", e->d_name);
        read_text(path, name, sizeof(name));
        if (adapter) {
            row(o, "Bus %u   %.30s", bus, name);
            continue;
        }
        snprintf(path, sizeof(path), I2C_DEVICES "/%s/driver", e->d_name);
        ssize_t n = readlink(path, link, sizeof(link) - 1);
        link[n > 0 ? n : 0] = 0;
        const char *driver = strrchr(link, '/');
        row(o, "%u 0x%02X  %.14s [%.15s]", bus, address, name,
            driver ? driver + 1 : "no driver");
    }
    closedir(d);
    if (!o->used)
        row(o, "No I2C buses registered");
}

static void gpio_info(struct output *o)
{
    DIR *d = opendir("/dev");
    if (!d) {
        row(o, "Cannot read /dev");
        return;
    }
    struct dirent *e;
    while (o->used < o->cap && (e = readdir(d))) {
        unsigned id;
        char tail;
        if (sscanf(e->d_name, "gpiochip%u%c", &id, &tail) != 1)
            continue;
        struct gpiochip_info chip = {0};
        int fd = openat(dirfd(d), e->d_name, O_RDONLY | O_CLOEXEC);
        if (fd < 0 || ioctl(fd, GPIO_GET_CHIPINFO_IOCTL, &chip) < 0) {
            row(o, "gpiochip%u   %.24s", id, strerror(errno));
            if (fd >= 0)
                close(fd);
            continue;
        }
        row(o, "gpiochip%u   %.24s", id, chip.label);
        unsigned failed = 0;
        for (unsigned i = 0; i < chip.lines && o->used < o->cap; ++i) {
            struct gpioline_info info = {.line_offset = i};
            if (ioctl(fd, GPIO_GET_LINEINFO_IOCTL, &info) < 0) {
                ++failed;
                continue;
            }
            const char *owner = info.consumer;
            if (!*owner)
                owner = info.flags & GPIOLINE_FLAG_KERNEL ? "in use" : "-";
            row(o, "%3u %-9.9s %-3s %s %.19s", i, info.name,
                info.flags & GPIOLINE_FLAG_IS_OUT ? "out" : "in",
                info.flags & GPIOLINE_FLAG_ACTIVE_LOW ? "AL" : "  ", owner);
        }
        if (failed)
            row(o, "%u lines unavailable", failed);
        close(fd);
    }
    closedir(d);
    if (!o->used)
        row(o, "No GPIO chips found");
}

/* A framebuffer copy alone does not prove a successful scanout.
 * Report the driver's evidence, including any later warnings. */
static void display_messages(struct output *o, char *log)
{
    int start = o->used;
    char *save = NULL;
    for (char *s = strtok_r(log, "\n", &save); s; s = strtok_r(NULL, "\n", &save)) {
        char *msg = strstr(s, "DISP2:");
        if (!msg)
            msg = strstr(s, "smooth display screen:");
        if (!msg)
            msg = strstr(s, "lcd0 keeping G1392 reset high");
        if (msg)
            row(o, "%.44s", msg);
    }
    if (o->used == start)
        row(o, "No DISP2 evidence in recent kernel log");
}

/* Read the retained tail without consuming the kernel log. */
static void display_log(struct output *o)
{
    enum { READ_ALL = 3, LOG_BYTES = 16384 };
    char *log = malloc(LOG_BYTES + 1);
    int n = log ? klogctl(READ_ALL, log, LOG_BYTES) : -1;
    if (n < 0) {
        row(o, "Kernel log unavailable");
    } else {
        log[n] = 0;
        display_messages(o, log);
    }
    free(log);
}

static void boot_fb_info(struct output *o, const char *fb)
{
    unsigned addr, width, height, bits, stride;
    int end = 0;
    if (sscanf(fb, "%8x,%8x,%8x,%8x,%8x%n", &addr, &width, &height, &bits, &stride, &end) != 5 ||
        (fb[end] && fb[end] != ',') || !addr || !width || !height || !bits || !stride) {
        row(o, "boot_fb0 unavailable or malformed");
        return;
    }
    row(o, "U-Boot  %ux%u  %u bpp", width, height, bits);
    row(o, "0x%08x  stride %u B", addr, stride);
}

static void display_info(struct output *o)
{
    uint32_t disp;
    if (read_file(DISP "/boot_disp", &disp, sizeof(disp)) == sizeof(disp))
        row(o, "boot_disp  0x%08x", (unsigned)ntohl(disp));
    else
        row(o, "boot_disp unavailable");

    char fb[128];
    read_text(DISP "/boot_fb0", fb, sizeof(fb));
    boot_fb_info(o, fb);

    int fd = open("/dev/fb0", O_RDONLY | O_CLOEXEC);
    struct fb_var_screeninfo var;
    struct fb_fix_screeninfo fix;
    if (fd >= 0 && ioctl(fd, FBIOGET_VSCREENINFO, &var) == 0 &&
        ioctl(fd, FBIOGET_FSCREENINFO, &fix) == 0) {
        row(o, "Linux  %ux%u  %u bpp", var.xres, var.yres, var.bits_per_pixel);
        row(o, "Stride %u B  offset %u,%u", fix.line_length, var.xoffset, var.yoffset);
        row(o, "R%u G%u B%u   bit offsets %u/%u/%u",
            var.red.length, var.green.length, var.blue.length,
            var.red.offset, var.green.offset, var.blue.offset);
    } else {
        row(o, "fb0 mode unavailable");
    }
    if (fd >= 0)
        close(fd);
    display_log(o);
}

static void system_info(struct output *o)
{
    char model[128];
    struct utsname u;
    struct sysinfo si;
    struct stat root, mnt;
    struct statvfs fs;
    if (read_text(DT "/model", model, sizeof(model)))
        row(o, "%.44s", model);
    if (!uname(&u)) {
        row(o, "Linux %.37s", u.release);
        row(o, "CPU %.16s   cores %ld", u.machine, sysconf(_SC_NPROCESSORS_ONLN));
    }
    if (!sysinfo(&si)) {
        row(o, "Uptime  %ldh %02ldm", (long)si.uptime / 3600, (long)si.uptime / 60 % 60);
        row(o, "RAM  %llu / %llu MiB free",
            (unsigned long long)si.freeram * si.mem_unit >> 20,
            (unsigned long long)si.totalram * si.mem_unit >> 20);
    }
    /* While USB sharing is active /mnt can just be a directory on /. */
    if (!stat("/", &root) && !stat("/mnt", &mnt) && root.st_dev != mnt.st_dev &&
        !statvfs("/mnt", &fs)) {
        row(o, "SD   %llu / %llu MiB available",
            (unsigned long long)fs.f_bavail * fs.f_frsize >> 20,
            (unsigned long long)fs.f_blocks * fs.f_frsize >> 20);
    } else {
        row(o, "SD storage unavailable");
    }
}

int wb_inspect(enum page page, char lines[][WB_COLS], int cap)
{
    struct output o = {lines, 0, cap};
    if (!lines || cap <= 0)
        return 0;
    switch (page) {
    case PAGE_I2C:     i2c_info(&o); break;
    case PAGE_GPIO:    gpio_info(&o); break;
    case PAGE_DISPLAY: display_info(&o); break;
    case PAGE_SYSTEM:  system_info(&o); break;
    default:           row(&o, "No inspector for this tool"); break;
    }
    return o.used;
}
