/* Linux: cc -std=c11 -Wall -Wextra -Werror serial_pty.c -o serial_pty && ./serial_pty */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#undef NDEBUG
#include <assert.h>
#include <poll.h>
#include <stdlib.h>

/* Exercise configure() without adding test-only device names to the public API. */
#include "../src/wb_serial.c"

static void wait_readable(int fd)
{
    struct pollfd p = { .fd = fd, .events = POLLIN };
    assert(poll(&p, 1, 1000) == 1);
    assert(p.revents & POLLIN);
}

int main(void)
{
    assert(port_name("ttyS2") && port_name("ttyUSB0") && port_name("ttyACM12"));
    assert(!port_name(NULL) && !port_name("ttyS") && !port_name("ttyS00"));
    assert(!port_name("../ttyS1") && !port_name("ttyUSB0/../ttyS1"));
    assert(!strcmp(reserved("ttyS0"), "Boot console"));
    assert(!strcmp(reserved("ttyS1"), "Bluetooth"));
    assert(!baud_speed(123) && baud_speed(115200) == B115200);
    assert(wb_serial_list(NULL, 0) == 0);

    int master = posix_openpt(O_RDWR | O_NONBLOCK | O_NOCTTY);
    assert(master >= 0 && grantpt(master) == 0 && unlockpt(master) == 0);
    int fd = open(ptsname(master), O_RDWR | O_NONBLOCK | O_NOCTTY);
    assert(fd >= 0);
    int observer = dup(fd);
    assert(observer >= 0);
    struct termios before, during, after;
    assert(tcgetattr(fd, &before) == 0);
    assert(configure(fd, B115200, 'X', 1) < 0 && serial_fd == -1);
    assert(configure(fd, B115200, 'N', 0) < 0 && serial_fd == -1);
    assert(configure(fd, B115200, 'N', 1) == 0);
    assert(tcgetattr(fd, &during) == 0);
    assert(cfgetispeed(&during) == B115200 && cfgetospeed(&during) == B115200);
    assert((during.c_cflag & (CSIZE | PARENB | CSTOPB | CRTSCTS)) == CS8);
    assert(!(during.c_lflag & (ICANON | ECHO | ISIG)));

    const unsigned char data[] = {0, 3, 10, 13, 17, 19, 0x80, 0xff};
    unsigned char buf[sizeof(data)];
    assert(wb_serial_read(buf, sizeof(buf)) == 0);
    assert(write(master, data, sizeof(data)) == (int)sizeof(data));
    wait_readable(fd);
    assert(wb_serial_read(buf, sizeof(buf)) == (int)sizeof(data));
    assert(!memcmp(buf, data, sizeof(data)));
    memset(buf, 0, sizeof(buf));
    assert(wb_serial_write(data, sizeof(data)) == (int)sizeof(data));
    wait_readable(master);
    assert(read(master, buf, sizeof(buf)) == (int)sizeof(data));
    assert(!memcmp(buf, data, sizeof(data)));

    wb_serial_close();
    wb_serial_close();
    assert(tcgetattr(observer, &after) == 0);
    assert(before.c_iflag == after.c_iflag && before.c_oflag == after.c_oflag);
    assert(before.c_cflag == after.c_cflag && before.c_lflag == after.c_lflag);
    assert(cfgetospeed(&before) == cfgetospeed(&after));
    close(observer);

    fd = open(ptsname(master), O_RDWR | O_NONBLOCK | O_NOCTTY);
    assert(fd >= 0 && configure(fd, B9600, 'N', 2) == 0);
    assert(tcgetattr(fd, &during) == 0);
    assert((during.c_cflag & (CSIZE | PARENB | CSTOPB | CRTSCTS)) == (CS8 | CSTOPB));
    close(master);
    assert(wb_serial_read(buf, sizeof(buf)) < 0 && serial_fd == -1);
    assert(wb_serial_error()[0]);
    puts("Serial port guard, raw 8N1, binary RX/TX, restore and disconnect passed");
    return 0;
}
