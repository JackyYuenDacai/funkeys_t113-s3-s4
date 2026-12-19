#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "wb_can.h"

#include <errno.h>
#include <linux/can.h>
#include <linux/can/netlink.h>
#include <linux/can/raw.h>
#include <linux/if_arp.h>
#include <linux/rtnetlink.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>

/* Link names (including physical vs virtual numbering) are board-dependent. */
static struct rtattr *find_attr(struct rtattr *attr, int len, unsigned type)
{
    for (; RTA_OK(attr, len); attr = RTA_NEXT(attr, len))
        if ((attr->rta_type & NLA_TYPE_MASK) == type)
            return attr;
    return NULL;
}

static struct rtattr *child(struct rtattr *parent, unsigned type)
{
    return parent ? find_attr(RTA_DATA(parent), RTA_PAYLOAD(parent), type) : NULL;
}

static bool parse_link(struct nlmsghdr *h, struct wb_can_link *out)
{
    if (h->nlmsg_len < NLMSG_LENGTH(sizeof(struct ifinfomsg)))
        return false;
    struct ifinfomsg *info = NLMSG_DATA(h);
    if (info->ifi_type != ARPHRD_CAN || info->ifi_index <= 0)
        return false;
    struct rtattr *name = find_attr(IFLA_RTA(info), IFLA_PAYLOAD(h), IFLA_IFNAME);
    if (!name || !RTA_PAYLOAD(name) || RTA_PAYLOAD(name) > sizeof(out->name) ||
        !memchr(RTA_DATA(name), 0, RTA_PAYLOAD(name)))
        return false;
    *out = (struct wb_can_link){ .index = info->ifi_index,
                                .up = (info->ifi_flags & IFF_UP) != 0 };
    memcpy(out->name, RTA_DATA(name), RTA_PAYLOAD(name));

    struct rtattr *link = find_attr(IFLA_RTA(info), IFLA_PAYLOAD(h), IFLA_LINKINFO);
    struct rtattr *kind = child(link, IFLA_INFO_KIND);
    struct rtattr *data = child(link, IFLA_INFO_DATA);
    struct rtattr *bt = child(data, IFLA_CAN_BITTIMING);
    struct rtattr *mode = child(data, IFLA_CAN_CTRLMODE);
    if (bt && RTA_PAYLOAD(bt) >= sizeof(struct can_bittiming))
        out->bitrate = ((struct can_bittiming *)RTA_DATA(bt))->bitrate;
    if (mode && RTA_PAYLOAD(mode) >= sizeof(struct can_ctrlmode)) {
        unsigned flags = ((struct can_ctrlmode *)RTA_DATA(mode))->flags;
        out->listen_only = (flags & CAN_CTRLMODE_LISTENONLY) &&
                           !(flags & CAN_CTRLMODE_LOOPBACK);
        out->configurable = kind && RTA_PAYLOAD(kind) == sizeof("can") &&
                            !memcmp(RTA_DATA(kind), "can", sizeof("can"));
    }
    return true;
}

/* One socket per request. A dump can span several datagrams. */
static int receive_reply(int fd, struct wb_can_link *links, size_t cap, bool dump)
{
    int count = 0;
    for (;;) {
        union { struct nlmsghdr hdr; unsigned char buf[32768]; } reply;
        struct sockaddr_nl from = {0};
        socklen_t addrlen = sizeof(from);
        ssize_t n = recvfrom(fd, reply.buf, sizeof(reply.buf), MSG_TRUNC,
                             (struct sockaddr *)&from, &addrlen);
        if (n < 0)
            return -errno;
        if (!n || (size_t)n > sizeof(reply.buf))
            return -EMSGSIZE;
        if (addrlen != sizeof(from) || from.nl_pid != 0)
            return -EPROTO;
        unsigned left = (unsigned)n;
        for (struct nlmsghdr *h = &reply.hdr; NLMSG_OK(h, left); h = NLMSG_NEXT(h, left)) {
            if (h->nlmsg_flags & NLM_F_DUMP_INTR)
                return -EAGAIN;
            if (h->nlmsg_type == NLMSG_DONE) {
                if (NLMSG_PAYLOAD(h, 0) >= sizeof(int) && *(int *)NLMSG_DATA(h))
                    return *(int *)NLMSG_DATA(h);
                return count;
            }
            if (h->nlmsg_type == NLMSG_ERROR) {
                if (NLMSG_PAYLOAD(h, 0) < sizeof(struct nlmsgerr))
                    return -EPROTO;
                return ((struct nlmsgerr *)NLMSG_DATA(h))->error;
            }
            if (h->nlmsg_type == RTM_NEWLINK && (size_t)count < cap) {
                if (parse_link(h, &links[count]))
                    ++count;
                if (!dump || (size_t)count == cap)
                    return count;
            }
        }
        if (left)
            return -EPROTO;
    }
}

static int request(struct nlmsghdr *h, struct wb_can_link *links, size_t cap)
{
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (fd < 0)
        return -errno;
    struct sockaddr_nl kernel = { .nl_family = AF_NETLINK };
    struct timeval timeout = { .tv_usec = 250000 };
    int rc;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0 ||
        sendto(fd, h, h->nlmsg_len, 0, (struct sockaddr *)&kernel, sizeof(kernel)) < 0)
        rc = -errno;
    else
        rc = receive_reply(fd, links, cap, (h->nlmsg_flags & NLM_F_DUMP) != 0);
    close(fd);
    return rc;
}

static int get_links(unsigned index, struct wb_can_link *links, size_t cap)
{
    struct { struct nlmsghdr hdr; struct ifinfomsg info; } msg = {
        .hdr = { .nlmsg_len = sizeof(msg), .nlmsg_type = RTM_GETLINK,
                 .nlmsg_flags = NLM_F_REQUEST | (index ? 0 : NLM_F_DUMP) },
        .info.ifi_index = index
    };
    return request(&msg.hdr, links, cap);
}

int wb_can_list(struct wb_can_link *links, size_t cap)
{
    if (!links || !cap)
        return -EINVAL;
    return get_links(0, links, cap);
}

/* Recheck the selected device in case a USB adapter was unplugged. */
static int check_link(const struct wb_can_link *link, bool starting)
{
    if (!link || !link->index)
        return -EINVAL;
    struct wb_can_link current;
    int rc = get_links(link->index, &current, 1);
    if (rc < 0)
        return rc;
    if (!rc || current.index != link->index ||
        strncmp(current.name, link->name, sizeof(current.name)))
        return -ENODEV;
    if (!starting)
        return current.up ? 0 : -ENETDOWN;
    if (current.up)
        return -EBUSY;
    return current.configurable ? 0 : -EOPNOTSUPP;
}

/* Fixed-size, 4-byte aligned attributes. Include mode and timing in the
 * same RTM_NEWLINK as IFF_UP so a rejected listen-only request cannot
 * accidentally start an active controller. */
struct start_msg {
    struct nlmsghdr hdr;
    struct ifinfomsg info;
    struct rtattr linkinfo, kind;
    char driver[4];
    struct rtattr data, timing;
    struct can_bittiming bt;
    struct rtattr mode;
    struct can_ctrlmode ctrl;
};

int wb_can_start(const struct wb_can_link *link, unsigned bitrate)
{
    if (!bitrate || bitrate > 1000000)
        return -EINVAL;
    int rc = check_link(link, true);
    if (rc < 0)
        return rc;
    struct start_msg msg = {
        .hdr = { .nlmsg_len = sizeof(msg), .nlmsg_type = RTM_NEWLINK,
                 .nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK },
        .info = { .ifi_index = link->index, .ifi_flags = IFF_UP, .ifi_change = IFF_UP },
        .linkinfo = { sizeof(msg) - offsetof(struct start_msg, linkinfo), IFLA_LINKINFO },
        .kind = { RTA_LENGTH(sizeof(msg.driver)), IFLA_INFO_KIND },
        .driver = "can",
        .data = { sizeof(msg) - offsetof(struct start_msg, data), IFLA_INFO_DATA },
        .timing = { RTA_LENGTH(sizeof(msg.bt)), IFLA_CAN_BITTIMING },
        .bt.bitrate = bitrate,
        .mode = { RTA_LENGTH(sizeof(msg.ctrl)), IFLA_CAN_CTRLMODE },
        /* sun4i_can prioritizes hardware loopback over listen-only. */
        .ctrl = { .mask = CAN_CTRLMODE_LISTENONLY | CAN_CTRLMODE_LOOPBACK,
                  .flags = CAN_CTRLMODE_LISTENONLY }
    };
    return request(&msg.hdr, NULL, 0);
}

int wb_can_open(const struct wb_can_link *link)
{
    int rc = check_link(link, false);
    if (rc < 0)
        return rc;
    int fd = socket(AF_CAN, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, CAN_RAW);
    if (fd < 0)
        return -errno;
    struct sockaddr_can addr = { .can_family = AF_CAN, .can_ifindex = link->index };
    int on = 1;
    /* Fall back to the delivery time on kernels without timestamps. */
    setsockopt(fd, SOL_SOCKET, SO_TIMESTAMP, &on, sizeof(on));
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        rc = -errno;
        close(fd);
        return rc;
    }
    return fd;
}

int wb_can_filter(int fd, int id)
{
    if (id < -1 || id > (int)CAN_EFF_MASK)
        return -EINVAL;
    struct can_filter filter = {0};
    if (id >= 0) {
        filter.can_id = id;
        filter.can_mask = CAN_EFF_MASK;
    }
    if (setsockopt(fd, SOL_CAN_RAW, CAN_RAW_FILTER, &filter, sizeof(filter)) < 0)
        return -errno;
    return 0;
}

int wb_can_read(int fd, struct wb_can_frame *out)
{
    if (!out)
        return -EINVAL;
    struct can_frame raw;
    struct iovec iov = { .iov_base = &raw, .iov_len = sizeof(raw) };
    struct timeval tv = {0};
    union { struct cmsghdr hdr; char buf[CMSG_SPACE(sizeof(tv))]; } control;
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
                          .msg_control = control.buf, .msg_controllen = sizeof(control) };
    ssize_t n = recvmsg(fd, &msg, MSG_DONTWAIT);
    if (n < 0)
        return errno == EAGAIN || errno == EINTR ? 0 : -errno;
    if (n != sizeof(raw) || (msg.msg_flags & MSG_TRUNC) || raw.can_dlc > CAN_MAX_DLEN ||
        (raw.can_id & CAN_ERR_FLAG))
        return -EPROTO;

    struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
    if (c && c->cmsg_level == SOL_SOCKET && c->cmsg_type == SO_TIMESTAMP &&
        c->cmsg_len == CMSG_LEN(sizeof(tv)))
        memcpy(&tv, CMSG_DATA(c), sizeof(tv));
    else
        gettimeofday(&tv, NULL);

    *out = (struct wb_can_frame){ .extended = (raw.can_id & CAN_EFF_FLAG) != 0,
                                 .rtr = (raw.can_id & CAN_RTR_FLAG) != 0,
                                 .len = raw.can_dlc };
    struct tm local;
    time_t seconds = tv.tv_sec;
    if (localtime_r(&seconds, &local)) {
        strftime(out->time, sizeof(out->time), "%H:%M:%S", &local);
        snprintf(out->time + 8, sizeof(out->time) - 8, ".%03u",
                 (unsigned)(tv.tv_usec / 1000) % 1000);
    }
    out->id = raw.can_id & (out->extended ? CAN_EFF_MASK : CAN_SFF_MASK);
    snprintf(out->ident, sizeof(out->ident), out->extended ? "%08X" : "%03X", out->id);
    if (out->rtr)
        snprintf(out->bytes, sizeof(out->bytes), "RTR [%u]", out->len);
    else {
        static const char hex[] = "0123456789ABCDEF";
        memcpy(out->data, raw.data, out->len);
        for (unsigned i = 0; i < out->len; ++i) {
            if (i)
                out->bytes[3*i - 1] = ' ';
            out->bytes[3*i] = hex[out->data[i] >> 4];
            out->bytes[3*i + 1] = hex[out->data[i] & 15];
        }
    }
    return 1;
}
