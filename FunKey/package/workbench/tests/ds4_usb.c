/* A synthetic hidraw inventory, including a node recycled during ioctl. */
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#define DS4_USB_FIXTURE
enum {
    O_RDONLY = 0, O_NONBLOCK = 1, O_NOFOLLOW = 2, O_CLOEXEC = 4,
    BUS_USB = 3, HIDIOCGRAWINFO = 100
};
#define HIDIOCGFEATURE(size) (200 + (size))
struct hidraw_devinfo { unsigned bustype, vendor, product; };
struct dirent { char d_name[32]; };
typedef unsigned DIR;
static DIR cursor;
static struct dirent nodes[] = {{"."}, {"hidraw"}, {"hidraw9x"}, {"hidraw0"}, {"hidraw1"}};
static const char *ids[2];
static unsigned count, reads, opens, closes;
static int report_size = 7, denied, hotplug, scan_error;
static struct hidraw_devinfo info = {BUS_USB, 0x054c, 0x05c4};
static unsigned char reports[2][7] = {
    {0x81, 0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54},
    {0x81, 1, 2, 3, 4, 5, 6}
};

static DIR *fixture_opendir(const char *path)
{
    assert(!strcmp(path, "/sys/class/hidraw"));
    if (scan_error) return NULL;
    cursor = 0;
    return &cursor;
}

static struct dirent *fixture_readdir(DIR *dir)
{
    assert(dir == &cursor);
    return cursor < count + 3 ? &nodes[cursor++] : NULL;
}

static int fixture_closedir(DIR *dir) { assert(dir == &cursor); return 0; }

static ssize_t fixture_readlink(const char *path, char *buf, size_t size)
{
    unsigned index;
    assert(sscanf(path, "/sys/class/hidraw/hidraw%u/device", &index) == 1 && index < count);
    return snprintf(buf, size, "../../../%s", ids[index]);
}

static int fixture_open(const char *path, int flags)
{
    unsigned index;
    assert(flags == (O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC));
    assert(sscanf(path, "/dev/hidraw%u", &index) == 1 && index < count);
    if (denied) return -1;
    ++opens;
    return 10 + index;
}

static int fixture_ioctl(int fd, int request, void *data)
{
    assert(fd == 10 || fd == 11);
    if (request == HIDIOCGRAWINFO) {
        memcpy(data, &info, sizeof(info));
        return 0;
    }
    assert(request == HIDIOCGFEATURE(7) && *(unsigned char *)data == 0x81);
    ++reads;
    if (hotplug) ids[fd-10] = "0003:054C:05C4.003F";
    memcpy(data, reports[fd-10], 7);
    return report_size;
}

static int fixture_close(int fd)
{
    assert(fd == 10 || fd == 11);
    ++closes;
    return 0;
}

#define opendir fixture_opendir
#define readdir fixture_readdir
#define closedir fixture_closedir
#define readlink fixture_readlink
#define open fixture_open
#define ioctl fixture_ioctl
#define close fixture_close
#include "../src/ds4_usb.c"

static void check(int present, const char *address)
{
    char actual[18] = "stale";
    assert(ds4_usb_address(actual) == !!address);
    assert(ds4_usb_attached() == !!present);
    assert(!strcmp(actual, address ? address : ""));
    assert(opens == closes);
}

int main(void)
{
    check(0, NULL);
    count = 1;
    ids[0] = "0005:054C:05C4.0001"; /* Bluetooth, not a USB attachment. */
    check(0, NULL);
    ids[0] = "0003:054C:0BA0.0002"; /* Wireless dongle */
    check(0, NULL);
    ids[0] = "0003:9999:09CC.0003";
    check(0, NULL);
    assert(!opens);
    ids[0] = "0003:054C:05C4.0004";
    denied = 1;
    check(1, NULL);
    denied = 0;
    info.bustype = 5;
    check(1, NULL);
    info.bustype = BUS_USB;
    assert(!reads);
    report_size = 5;
    check(1, NULL);
    report_size = 7;
    reports[0][0] = 0x13;
    check(1, NULL);
    reports[0][0] = 0x81;
    check(1, "54:76:98:BA:DC:FE");
    unsigned before = reads;
    check(1, "54:76:98:BA:DC:FE");
    assert(reads == before); /* No further control transfer for the same plug. */
    scan_error = 1;
    check(1, NULL);
    scan_error = 0;
    count = 2;
    ids[1] = "0003:054C:05C4.0005";
    check(1, NULL); /* Two distinct addresses. */
    memcpy(reports[1], reports[0], 7);
    check(1, "54:76:98:BA:DC:FE");
    count = 0;
    check(0, NULL);
    count = 1;
    ids[0] = "0003:054c:09cc.0006";
    info.product = 0x09cc;
    memset(reports[0] + 1, 0xff, 6);
    check(1, NULL);
    memset(reports[0] + 1, 0, 6);
    check(1, NULL);
    reports[0][6] = 0x5a;
    check(1, "5A:00:00:00:00:00");
    ids[0] = "0003:054C:09CC.0007";
    hotplug = 1;
    check(1, NULL);
    puts("DS4 USB enrollment, report validation, hotplug and ambiguity checks passed");
    return 0;
}
