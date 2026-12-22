/* Exercise the RTU client with a nonblocking serial link and a fake clock. */
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "modbus.h"
#include "wb_serial.h"

static uint32_t now;
static bool opened, unplugged, custom;
static unsigned opens, requests;
static uint8_t tx[8], rx[13];
static size_t sent, pending;
static enum { GOOD, BAD_CRC, WRONG_UNIT, EXCEPTION, SILENT } reply;

uint32_t wb_millis(void) { return now; }

int wb_serial_list(struct wb_serial_port *out, size_t cap)
{
    assert(cap >= 2);
    out[0] = (struct wb_serial_port){"ttyUSB0", "Available", true};
    out[1] = (struct wb_serial_port){"ttyS0", "Boot console", false};
    return 2;
}

int wb_serial_open_config(const char *name, unsigned baud, char parity, unsigned stops)
{
    assert(!opened && !strcmp(name, "ttyUSB0"));
    if (custom) assert(baud == 19200 && parity == 'O' && stops == 1);
    else assert(baud == 9600 && parity == 'E' && stops == 1);
    ++opens;
    opened = true;
    sent = pending = 0;
    return 0;
}

void wb_serial_close(void) { opened = false; }
const char *wb_serial_error(void) { return "Unplugged"; }

static void respond(void)
{
    if (custom) {
        assert(tx[0] == 11 && tx[1] == 3);
        assert(tx[2] == 3 && tx[3] == 232); /* Register 1000 */
    } else {
        assert(tx[0] == 1 || tx[0] == 2);
        assert(tx[1] == (tx[0] == 1 ? 3 : 4));
        assert(!tx[2] && !tx[3]);
    }
    assert(!tx[4] && tx[5] == 4);
    assert(modbus_crc(tx, 6) == (uint16_t)(tx[6] | tx[7] << 8));
    ++requests;
    if (reply == SILENT) return;
    rx[0] = tx[0] + (reply == WRONG_UNIT);
    rx[1] = tx[1];
    if (reply == EXCEPTION) {
        rx[1] |= 0x80;
        rx[2] = 2; /* Illegal data address */
        pending = 3;
    } else {
        rx[2] = 8;
        for (unsigned i = 0; i < 4; ++i) {
            unsigned value = 4100 + tx[0] + i;
            rx[3 + 2*i] = value >> 8;
            rx[4 + 2*i] = (uint8_t)value;
        }
        pending = 11;
    }
    uint16_t crc = modbus_crc(rx, pending);
    rx[pending++] = (uint8_t)crc;
    rx[pending++] = (crc >> 8) ^ (reply == BAD_CRC);
}

int wb_serial_write(const void *buf, size_t n)
{
    assert(opened && n && n <= sizeof(tx) - sent && !pending);
    if (n > 3) n = 3;
    memcpy(tx + sent, buf, n);
    sent += n;
    if (sent == sizeof(tx)) {
        sent = 0;
        respond();
    }
    return (int)n;
}

int wb_serial_read(void *buf, size_t n)
{
    assert(opened);
    if (unplugged) {
        opened = false;
        return -1;
    }
    if (n > pending) n = pending;
    if (n > 3) n = 3;
    memcpy(buf, rx, n);
    pending -= n;
    memmove(rx, rx + n, pending);
    return (int)n;
}

static void tick(void)
{
    now += 20;
    modbus_tick(now);
}

static void wait_row(int row, const char *text)
{
    struct view v;
    for (int i = 0; i < 100; ++i) {
        tick();
        assert(modbus_busy());
        v = (struct view){0};
        modbus_view(&v);
        if (strstr(v.lines[row], text)) return;
    }
    fprintf(stderr, "Expected %s in row %d, got %s\n", text, row, v.lines[row]);
    assert(0);
}

int main(void)
{
    assert(modbus_crc((const uint8_t *)"123456789", 9) == 0x4b37);
    now = UINT32_MAX - 100;
    modbus_enter();
    assert(!modbus_tap(3)); /* Two devices */
    assert(!modbus_tap(4)); /* Select the second */
    assert(!modbus_tap(6)); /* Input registers */
    tick();
    assert(!modbus_busy() && !opens && !requests);
    assert(!modbus_tap(9) && opened && !requests);
    wait_row(0, "4101");
    wait_row(1, "4102");
    assert(requests >= 2);
    assert(!modbus_key(WB_B) && !opened && !modbus_busy());
    assert(modbus_key(WB_B));
    modbus_leave();

    /* A failed read must not become a valid value, and the next poll
     * must still be able to recover on the same port. */
    modbus_enter();
    reply = BAD_CRC;
    assert(!modbus_tap(9));
    wait_row(0, "CRC");
    reply = WRONG_UNIT;
    wait_row(0, "Unexpected");
    reply = EXCEPTION;
    wait_row(0, "Exception");
    reply = SILENT;
    wait_row(0, "Timeout");
    reply = GOOD;
    wait_row(0, "4101");
    assert(opens == 2);
    unplugged = true;
    for (int i = 0; modbus_busy() && i < 100; ++i) tick();
    assert(!modbus_busy() && !opened);
    modbus_leave();

    /* Port restrictions, addressing bounds and the digit editor. */
    unplugged = false;
    custom = true;
    modbus_enter();
    modbus_tap(0);
    modbus_tap(9);
    assert(!opened && !modbus_busy());
    modbus_key(WB_START); /* Rescan selects the available adapter. */
    modbus_tap(1);
    modbus_tap(2);
    modbus_tap(5);
    modbus_key(WB_DOWN); /* Zero is reserved for broadcast. */
    modbus_key(WB_A);
    struct view v = {0};
    modbus_view(&v);
    assert(strstr(v.lines[2], "1 to 247"));
    modbus_key(WB_UP);
    modbus_key(WB_LEFT);
    modbus_key(WB_UP);
    modbus_key(WB_A);
    modbus_tap(7);
    for (int i = 0; i < 3; ++i) modbus_key(WB_LEFT);
    modbus_key(WB_UP);
    modbus_key(WB_A);
    modbus_tap(9);
    wait_row(0, "4111");
    modbus_tap(0);
    wait_row(3, "4114");
    assert(!modbus_key(WB_B) && modbus_busy());
    modbus_leave();
    assert(!opened && opens == 3);
    puts("Modbus RTU polling, fragmented transfers, exceptions and recovery passed");
    return 0;
}
