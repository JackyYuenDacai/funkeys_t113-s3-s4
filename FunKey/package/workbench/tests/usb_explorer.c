/* Build as a single translation unit to exercise the real sysfs scanner. */
#define _POSIX_C_SOURCE 200809L
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void put(const char *path, const char *value)
{
    FILE *f = fopen(path, "wb");
    assert(f && fputs(value, f) >= 0 && !fclose(f));
}

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define make_dir(p) assert(!_mkdir(p))
#define drop_dir(p) assert(!_rmdir(p))
#define pid() _getpid()
/* A colon names an NTFS alternate stream, so use another separator. */
#define USB_INTERFACE_SEPARATOR '#'
#define SEP "#"
/* Windows CI can run without permission to create symlinks. Model only
 * the kernel's readlink call using fixture files containing link targets. */
#define make_link(value, path) put(path, value)
static ssize_t fixture_readlink(const char *path, char *dest, size_t size)
{
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    size_t n = fread(dest, 1, size, f);
    fclose(f);
    return (ssize_t)n;
}
#define readlink fixture_readlink
#else
#define make_dir(p) assert(!mkdir(p, 0700))
#define drop_dir(p) assert(!rmdir(p))
#define pid() getpid()
#define SEP ":"
#define make_link(value, path) assert(!symlink(value, path))
#endif

#define USB_SYSFS "sys"
#include "../src/usb_explorer.c"

static struct view v;

static void inspect(const char *title)
{
    usb_explorer_view(&v);
    assert(!strcmp(v.title, title));
    for (int i = 0; i < WB_ROWS; ++i) assert(strlen(v.lines[i]) <= 40);
}

static bool contains(const char *value)
{
    for (int i = 0; i < WB_ROWS; ++i)
        if (strstr(v.lines[i], value)) return true;
    return false;
}

static void device(const char *name, bool add)
{
    char path[96], vid[128], pidfile[128];
    snprintf(path, sizeof(path), BUS "/%s", name);
    snprintf(vid, sizeof(vid), "%s/idVendor", path);
    snprintf(pidfile, sizeof(pidfile), "%s/idProduct", path);
    if (add) {
        make_dir(path);
        put(vid, "0403\n");
        put(pidfile, "6001\n");
    } else {
        assert(!unlink(vid) && !unlink(pidfile));
        drop_dir(path);
    }
}

static void interfaces(bool add)
{
    for (int i = 0; i < 4; ++i) {
        char path[64], number[96], cls[96], text[16];
        snprintf(path, sizeof(path), BUS "/1-1" SEP "1.%d", i);
        snprintf(number, sizeof(number), "%s/bInterfaceNumber", path);
        snprintf(cls, sizeof(cls), "%s/bInterfaceClass", path);
        if (add) {
            make_dir(path);
            snprintf(text, sizeof(text), "%02d\n", i);
            put(number, text);
            put(cls, i == 0 ? "ff\n" : "02\n");
        } else {
            assert(!unlink(number) && !unlink(cls));
            drop_dir(path);
        }
    }
}

int main(void)
{
    char temp[64];
    snprintf(temp, sizeof(temp), "wb-usb-%ld", (long)pid());
    make_dir(temp);
    assert(!chdir(temp));
    usb_explorer_enter();
    assert(!usb_explorer_busy());
    inspect("USB devices");
    assert(contains("unavailable") && v.selected == -1);
    make_dir("sys");
    make_dir("sys/bus");
    make_dir("sys/bus/usb");
    make_dir(BUS);
    make_dir("sys/class");
    make_dir(TTY);
    device("usb1", true);
    device("1-5", true);
    put(BUS "/1-5/idVendor", "400x\n");
    assert(!usb_explorer_key(WB_START));
    inspect("USB devices");
    assert(contains("No USB peripherals"));
    assert(!usb_explorer_tick(UINT32_MAX - 1000));
    device("1-1", true);
    device("1-10", true);
    interfaces(true);
    put(BUS "/1-1/product", "Sensor\tlink\n");
    put(BUS "/1-1/manufacturer", "Maker\n");
    put(BUS "/1-1/speed", "12\n");
    put(BUS "/1-1/devnum", "4\n");
    make_link("../../../../drivers/ftdi_sio", BUS "/1-1" SEP "1.0/driver");
    make_link("../../devices/usb1/1-1/1-1" SEP "1.0/ttyUSB2/tty/ttyUSB2", TTY "/ttyUSB2");
    make_link("../../devices/usb1/1-1/1-1" SEP "1.3/tty/ttyACM5", TTY "/ttyACM5");
    make_link("../../devices/usb1/1-10/1-10" SEP "1.0/tty/ttyUSB9", TTY "/ttyUSB9");
    assert(!usb_explorer_tick(498) && usb_explorer_tick(499));
    inspect("USB devices");
    assert(strstr(v.subtitle, "2 connected") && strstr(v.lines[0], "0403:6001"));
    assert(contains("Sensor?link"));
    assert(!usb_explorer_tap(-1) && !usb_explorer_tap(WB_ROWS));
    assert(!usb_explorer_tap(0));
    inspect("USB details");
    assert(strstr(v.subtitle, "0403") && strstr(v.subtitle, "6001"));
    assert(contains("Maker") && contains("12 Mbit/s") && contains("Vendor specific"));
    assert(contains("ftdi_sio") && contains("/dev/ttyUSB2") && contains("Unbound"));
    assert(!contains("ttyUSB9"));
    assert(!usb_explorer_key(WB_RIGHT));
    inspect("USB details");
    assert(contains("/dev/ttyACM5") && contains("Communications"));
    assert(!usb_explorer_tap(0));
    inspect("USB details");
    assert(contains("Sensor?link"));
    assert(!usb_explorer_tick(1999));
    put(BUS "/1-1/devnum", "5\n");
    assert(usb_explorer_tick(3499));
    inspect("USB devices"); /* Replacement on the same port. */
    assert(!usb_explorer_key(WB_DOWN) && !usb_explorer_key(WB_A));
    inspect("USB details");
    assert(strstr(v.subtitle, "1-10") && contains("No active interfaces"));
    device("1-10", false);
    assert(usb_explorer_tick(4999));
    inspect("USB devices");
    assert(v.selected == 0 && strstr(v.subtitle, "1 connected"));
    assert(!usb_explorer_key(WB_A) && !usb_explorer_key(WB_B));
    assert(usb_explorer_key(WB_B));
    usb_explorer_leave();
    assert(!unlink(TTY "/ttyUSB2") && !unlink(TTY "/ttyUSB9") && !unlink(TTY "/ttyACM5"));
    assert(!unlink(BUS "/1-1" SEP "1.0/driver"));
    assert(!unlink(BUS "/1-1/product") && !unlink(BUS "/1-1/manufacturer"));
    assert(!unlink(BUS "/1-1/speed") && !unlink(BUS "/1-1/devnum"));
    interfaces(false);
    device("1-1", false);
    device("1-5", false);
    device("usb1", false);
    drop_dir(TTY);
    drop_dir("sys/class");
    drop_dir(BUS);
    drop_dir("sys/bus/usb");
    drop_dir("sys/bus");
    drop_dir("sys");
    assert(!chdir(".."));
    drop_dir(temp);
    puts("USB enumeration, interface and serial ownership, hotplug and scrolling passed");
    return 0;
}
