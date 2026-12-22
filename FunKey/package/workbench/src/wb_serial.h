#ifndef WB_SERIAL_H
#define WB_SERIAL_H

#include <stdbool.h>
#include <stddef.h>

struct wb_serial_port {
    char name[32];    /* basename, e.g. ttyUSB0 */
    char status[32];  /* availability or reason for reservation */
    bool available;
};

/* Single session owned by the UI thread. Negative results set wb_serial_error(). */
int wb_serial_list(struct wb_serial_port *ports, size_t cap);
int wb_serial_open(const char *name, unsigned baud);
/* Raw 8-bit data. Parity 'N', 'E' or 'O', with one or two stop bits. */
int wb_serial_open_config(const char *name, unsigned baud, char parity, unsigned stop_bits);
void wb_serial_close(void);

/* Nonblocking. Returns byte count, possibly short, zero for would-block.
 * A transport error disconnects the port. */
int wb_serial_read(void *buf, size_t size);
int wb_serial_write(const void *buf, size_t size);
const char *wb_serial_error(void);

#endif
