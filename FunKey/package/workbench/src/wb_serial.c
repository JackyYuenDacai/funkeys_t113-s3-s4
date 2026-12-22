/* Linux UART / USB serial transport. Discovery never opens a serial device. */
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#include "wb_serial.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <termios.h>
#include <unistd.h>

static int serial_fd = -1;
static struct termios saved;
static char last_error[96];

const char *wb_serial_error(void)
{
    return last_error;
}

static int fail(const char *msg)
{
    snprintf(last_error, sizeof(last_error), "%s", msg);
    return -1;
}

static bool port_name(const char *name)
{
    const char *n;
    if (!name || strlen(name) >= sizeof(((struct wb_serial_port *)0)->name))
        return false;
    if (!strncmp(name, "ttyUSB", 6) || !strncmp(name, "ttyACM", 6))
        n = name + 6;
    else if (!strncmp(name, "ttyS", 4))
        n = name + 4;
    else
        return false;
    return *n && !(n[0] == '0' && n[1]) && !n[strspn(n, "0123456789")];
}

static const char *reserved(const char *name)
{
    if (!strcmp(name, "ttyS0")) return "Boot console";
    if (!strcmp(name, "ttyS1")) return "Bluetooth";

    /* Check at connect time as well as discovery, including USB consoles. */
    FILE *f = fopen("/proc/consoles", "r");
    if (!f) f = fopen("/sys/class/tty/console/active", "r");
    if (!f) return "Console unknown";
    char token[64];
    const char *reason = NULL;
    while (fscanf(f, "%63s", token) == 1) {
        if (!strcmp(token, name)) {
            reason = "System console";
            break;
        }
    }
    if (ferror(f)) reason = "Console unknown";
    fclose(f);
    return reason;
}

/* Ignore stale device nodes and aliases to reserved UARTs. */
static bool port_device(const char *name, dev_t dev)
{
    char path[64];
    unsigned maj, min;
    snprintf(path, sizeof(path), "/sys/class/tty/%.31s/dev", name);
    FILE *f = fopen(path, "r");
    if (!f) return false;
    bool match = fscanf(f, "%u:%u", &maj, &min) == 2 && makedev(maj, min) == dev;
    fclose(f);
    return match;
}

int wb_serial_list(struct wb_serial_port *ports, size_t cap)
{
    if (!cap) return 0;
    if (!ports) return fail("Missing port list");
    DIR *dir = opendir("/dev");
    if (!dir) return fail(strerror(errno));
    size_t n = 0;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        const char *name = entry->d_name;
        struct stat st;
        if (!port_name(name) ||
            fstatat(dirfd(dir), name, &st, AT_SYMLINK_NOFOLLOW) ||
            !S_ISCHR(st.st_mode) || !port_device(name, st.st_rdev))
            continue;
        const char *reason = reserved(name);
        struct wb_serial_port p = { .available = !reason };
        snprintf(p.name, sizeof(p.name), "%.31s", name);
        snprintf(p.status, sizeof(p.status), "%s", reason ? reason : "Available");
        /* Prefer usable ports even when the caller has only a few slots. */
        size_t i = 0;
        while (i < n && (ports[i].available > p.available ||
               (ports[i].available == p.available && strcmp(ports[i].name, name) < 0)))
            ++i;
        if (i == cap) continue;
        if (n < cap) ++n;
        memmove(ports + i + 1, ports + i, (n - i - 1) * sizeof(p));
        ports[i] = p;
    }
    closedir(dir);
    return (int)n;
}

static speed_t baud_speed(unsigned baud)
{
    switch (baud) {
    case 1200: return B1200;
    case 2400: return B2400;
    case 4800: return B4800;
    case 9600: return B9600;
    case 19200: return B19200;
    case 38400: return B38400;
    case 57600: return B57600;
    case 115200: return B115200;
    case 230400: return B230400;
    case 460800: return B460800;
    case 921600: return B921600;
    default: return 0;
    }
}

void wb_serial_close(void)
{
    if (serial_fd < 0) return;
    tcsetattr(serial_fd, TCSANOW, &saved);
    ioctl(serial_fd, TIOCNXCL, NULL);
    close(serial_fd);
    serial_fd = -1;
}

/* On success the session takes ownership of fd. */
static int configure(int fd, speed_t speed, char parity, unsigned stop_bits)
{
    if ((parity != 'N' && parity != 'E' && parity != 'O') ||
        (stop_bits != 1 && stop_bits != 2))
        return fail("Unsupported serial format");
    int exclusive = 0;
    if (flock(fd, LOCK_EX | LOCK_NB) || ioctl(fd, TIOCGEXCL, &exclusive))
        return fail(strerror(errno));
    if (exclusive) return fail("Port busy");
    if (tcgetattr(fd, &saved) || ioctl(fd, TIOCEXCL, NULL))
        return fail(strerror(errno));

    struct termios t = saved;
    cfmakeraw(&t);
    t.c_iflag &= ~(IXOFF | IXANY | INPCK | IGNPAR);
    tcflag_t mask = CRTSCTS | CSTOPB | PARENB | PARODD | CSIZE;
#ifdef CMSPAR
    mask |= CMSPAR;
#endif
    tcflag_t format = CS8;
    if (stop_bits == 2) format |= CSTOPB;
    if (parity != 'N') {
        t.c_iflag |= INPCK;
        format |= PARENB;
        if (parity == 'O') format |= PARODD;
    }
    t.c_cflag = (t.c_cflag & ~mask) | format | CREAD | CLOCAL;
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    if (cfsetispeed(&t, speed) || cfsetospeed(&t, speed) ||
        tcsetattr(fd, TCSANOW, &t)) {
        fail(strerror(errno));
        ioctl(fd, TIOCNXCL, NULL);
        return -1;
    }
    if (tcgetattr(fd, &t) || cfgetospeed(&t) != speed ||
        (t.c_cflag & mask) != format) {
        tcsetattr(fd, TCSANOW, &saved);
        ioctl(fd, TIOCNXCL, NULL);
        return fail("Port rejected format or baud");
    }
    serial_fd = fd;
    return 0;
}

int wb_serial_open(const char *name, unsigned baud)
{
    return wb_serial_open_config(name, baud, 'N', 1);
}

int wb_serial_open_config(const char *name, unsigned baud, char parity, unsigned stop_bits)
{
    if (serial_fd >= 0) return fail("Already connected");
    if (!port_name(name)) return fail("Invalid serial port");
    const char *reason = reserved(name);
    if (reason) return fail(reason);
    speed_t speed = baud_speed(baud);
    if (!speed) return fail("Unsupported baud");

    char path[40];
    snprintf(path, sizeof(path), "/dev/%.31s", name);
    int fd = open(path, O_RDWR | O_NOFOLLOW | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return fail(strerror(errno));
    struct stat st;
    if (fstat(fd, &st) || !S_ISCHR(st.st_mode) || !port_device(name, st.st_rdev)) {
        close(fd);
        return fail("Unknown serial device");
    }
    if (configure(fd, speed, parity, stop_bits) < 0) {
        close(fd);
        return -1;
    }
    return 0;
}

/* One bounded syscall per call, leaving time for display and controller input. */
static int transfer(int result)
{
    if (result > 0) return result;
    if (result < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
    fail(result == 0 ? "Port disconnected" : strerror(errno));
    wb_serial_close();
    return -1;
}

int wb_serial_read(void *buf, size_t size)
{
    if (serial_fd < 0) return fail("Not connected");
    if (!size) return 0;
    return transfer((int)read(serial_fd, buf, size > 4096 ? 4096 : size));
}

int wb_serial_write(const void *buf, size_t size)
{
    if (serial_fd < 0) return fail("Not connected");
    if (!size) return 0;
    return transfer((int)write(serial_fd, buf, size > 4096 ? 4096 : size));
}
