#ifndef WB_CAN_H
#define WB_CAN_H

#include <stdbool.h>
#include <stddef.h>

struct wb_can_link {
    char name[16];
    unsigned index, bitrate;
    bool up, listen_only, configurable;
};

struct wb_can_frame {
    unsigned id;
    bool extended, rtr;
    unsigned len;
    unsigned char data[8];
    char time[16], ident[10], bytes[24];
};

/* All calls return negative errno on failure. */
int wb_can_list(struct wb_can_link *links, size_t cap); /* count copied */
/* Explicitly bring a DOWN hardware link up in listen-only mode.
 * This persists until the link is reconfigured. Refresh the list on success. */
int wb_can_start(const struct wb_can_link *link, unsigned bitrate);
/* Passive capture on an already-UP link. Caller closes the returned fd. */
int wb_can_open(const struct wb_can_link *link);
/* Match one numeric ID in either format or use -1 to accept all. */
int wb_can_filter(int fd, int id);
int wb_can_read(int fd, struct wb_can_frame *out); /* 1 frame, 0 if empty */

#endif
