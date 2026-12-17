/* Linux host tests. No interface configuration, hardware or privileges needed. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#undef NDEBUG
#include "wb_can.h"

#include <assert.h>
#include <errno.h>
#include <linux/can.h>
#include <linux/can/raw.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static void test_frames(void)
{
    int pair[2];
    assert(socketpair(AF_UNIX, SOCK_DGRAM, 0, pair) == 0);
    struct wb_can_frame out;
    assert(wb_can_read(pair[1], &out) == 0);
    struct can_frame in = { .can_id = 0xAU, .can_dlc = 8,
                            .data = { 0, 0xff, 0x78, 0x80, 4, 5, 6, 7 } };
    assert(send(pair[0], &in, sizeof(in), 0) == CAN_MTU);
    assert(wb_can_read(pair[1], &out) == 1);
    assert(strlen(out.time) == 12 && out.time[8] == '.');
    assert(!out.extended && !out.rtr && out.id == 0xA);
    assert(strcmp(out.ident, "00A") == 0);
    assert(out.len == 8 && memcmp(in.data, out.data, out.len) == 0);
    assert(strcmp(out.bytes, "00 FF 78 80 04 05 06 07") == 0);

    int on = 1;
    assert(setsockopt(pair[1], SOL_SOCKET, SO_TIMESTAMP, &on, sizeof(on)) == 0);
    in.can_id = CAN_EFF_FLAG | CAN_RTR_FLAG | 0x1abcdef0;
    in.can_dlc = 3;
    assert(send(pair[0], &in, sizeof(in), 0) == CAN_MTU);
    assert(wb_can_read(pair[1], &out) == 1);
    assert(strlen(out.time) == 12 && out.extended && out.rtr);
    assert(out.id == 0x1abcdef0 && strcmp(out.ident, "1ABCDEF0") == 0);
    assert(strcmp(out.bytes, "RTR [3]") == 0 && out.data[1] == 0);

    in.can_id = CAN_EFF_FLAG | 1;
    in.can_dlc = 0;
    assert(send(pair[0], &in, sizeof(in), 0) == CAN_MTU);
    assert(wb_can_read(pair[1], &out) == 1);
    assert(strcmp(out.ident, "00000001") == 0 && !out.bytes[0]);
    in.can_dlc = 9;
    assert(send(pair[0], &in, sizeof(in), 0) == CAN_MTU);
    assert(wb_can_read(pair[1], &out) == -EPROTO);
    assert(send(pair[0], &in, 5, 0) == 5);
    assert(wb_can_read(pair[1], &out) == -EPROTO);
    assert(wb_can_read(pair[1], &out) == 0);
    close(pair[0]);
    close(pair[1]);
}

static void test_filters(void)
{
    assert(wb_can_filter(-1, -2) == -EINVAL);
    assert(wb_can_filter(-1, 0x20000000) == -EINVAL);
    int fd = socket(AF_CAN, SOCK_RAW, CAN_RAW);
    if (fd < 0) {
        printf("Skipping SocketCAN filter check: %s\n", strerror(errno));
        return;
    }
    struct can_filter f;
    socklen_t len = sizeof(f);
    assert(wb_can_filter(fd, 0x121) == 0);
    assert(getsockopt(fd, SOL_CAN_RAW, CAN_RAW_FILTER, &f, &len) == 0);
    assert(len == sizeof(f) && f.can_id == 0x121 && f.can_mask == CAN_EFF_MASK);
    assert(wb_can_filter(fd, -1) == 0);
    assert(getsockopt(fd, SOL_CAN_RAW, CAN_RAW_FILTER, &f, &len) == 0);
    assert(len == sizeof(f) && !f.can_mask);
    close(fd);
}

int main(void)
{
    struct wb_can_link links[4];
    assert(wb_can_start(NULL, 500000) == -EINVAL);
    assert(wb_can_open(NULL) == -EINVAL);
    /* The loopback adapter must never show up in a CAN link dump. */
    int count = wb_can_list(links, 4);
    assert(count >= 0 && count <= 4);
    for (int i = 0; i < count; ++i)
        assert(links[i].index && strcmp(links[i].name, "lo"));
    test_frames();
    test_filters();
    puts("CAN backend tests passed");
    return 0;
}
