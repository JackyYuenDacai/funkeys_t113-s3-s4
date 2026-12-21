/* Test monitor workflows against deterministic CAN and UART fixtures. */
#ifdef NDEBUG
#undef NDEBUG
#endif

#include "../src/wb.h"
#include "../src/wb_can.h"
#include "../src/wb_serial.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static struct view v;
static bool link_up, opened, unplug;
static int pending, filter_id, sent;
static size_t saved;
static unsigned char log_bytes[32769];
static char log_type[16];
static uint32_t tick;
uint32_t wb_millis(void) { return tick; }

int wb_can_list(struct wb_can_link *l, size_t cap)
{
    assert(cap >= 1);
    *l = (struct wb_can_link){ "can0", 2, 500000, link_up, link_up, true };
    return 1;
}

int wb_can_start(const struct wb_can_link *link, unsigned rate)
{
    assert(!link->up && rate == 500000);
    link_up = true;
    return 0;
}

int wb_can_open(const struct wb_can_link *link)
{
    assert(link->up);
    return dup(1);
}

int wb_can_filter(int fd, int id)
{
    assert(fd >= 0);
    filter_id = id;
    return 0;
}

int wb_can_read(int fd, struct wb_can_frame *f)
{
    assert(fd >= 0);
    if (!pending) return 0;
    *f = (struct wb_can_frame){ .id = 0x1fffffff, .extended = true, .len = 8,
                               .data = {1,2,3,4,5,6,7,8}, .time = "12:34:56.789", .ident = "1FFFFFFF",
                               .bytes = "01 02 03 04 05 06 07 08" };
    --pending;
    return 1;
}

int wb_serial_list(struct wb_serial_port *p, size_t cap)
{
    assert(cap >= 2);
    p[0] = (struct wb_serial_port){ "ttyS0", "Console", false };
    p[1] = (struct wb_serial_port){ "ttyUSB0", "Available", true };
    return 2;
}

int wb_serial_open(const char *name, unsigned rate)
{
    assert(!strcmp(name, "ttyUSB0") && rate == 115200);
    opened = true;
    return 0;
}

void wb_serial_close(void) { opened = false; }
const char *wb_serial_error(void) { return "Unplugged"; }

int wb_serial_read(void *data, size_t len)
{
    assert(opened);
    if (unplug) return -EIO;
    int n = len < (size_t)pending ? (int)len : pending;
    for (int i = 0; i < n; i++)
        ((unsigned char *)data)[i] = (unsigned char)--pending;
    return n;
}

int wb_serial_write(const void *data, size_t len)
{
    assert(opened);
    if (sent == 0) assert(len == 1 && *(const unsigned char *)data == 0x10);
    else assert(len == 4 && !memcmp(data, "AT\r\n", len));
    sent++;
    return (int)len;
}

void wb_home(void) { debug_leave(); }

int wb_save_log(const char *prefix, const char *data, size_t len)
{
    assert(strlen(prefix) < sizeof(log_type));
    strcpy(log_type, prefix);
    assert(len < sizeof(log_bytes));
    memcpy(log_bytes, data, len);
    log_bytes[len] = 0;
    saved = len;
    return 0;
}

static void keys(const char *seq)
{
    const char map[] = "UDLRABS";
    while (*seq) {
        const char *k = strchr(map, *seq++);
        assert(k);
        debug_key((enum key)(k - map));
    }
    v = (struct view){ .selected = -1 };
    debug_view(&v);
}

int main(void)
{
    debug_enter(PAGE_CAN);
    assert(!debug_capturing());
    keys("AA");
    assert(!link_up); /* default confirmation cancels */
    keys("A");
    debug_tap_row(5);
    assert(!link_up); /* touching the confirm row only selects it */
    keys("A");
    assert(link_up && debug_capturing());
    pending = 257;
    assert(debug_tick() && pending == 1);
    assert(debug_tick());
    keys("A");
    pending = 10;
    assert(!debug_capturing());
    assert(!debug_tick() && pending == 0);
    keys("UA");
    assert(strstr(v.lines[1], "34:56.789 1FFFFFFF 01 02 03 04 05 06 07 08"));
    keys("RULA"); /* digit 1, move left, apply */
    assert(filter_id == 1);
    keys("BDDDA");
    assert(filter_id == -1);
    keys("BUUA");
    assert(!strcmp(log_type, "can") && saved == 256 * 46 && log_bytes[saved - 1] == '\n');
    keys("UA");
    assert(!strcmp(log_type, "can-csv") && strstr((char *)log_bytes, "time,id,format,rtr,dlc"));
    keys("UUA");
    assert(!strcmp(v.title, "CAN activity") && strstr(v.lines[1], "1FFFFFFF"));
    tick += 1500;
    assert(debug_tick()); /* An idle bus still updates its rates. */
    keys("AA"); /* Choose the captured ID and arm a trigger. */
    assert(debug_capturing());
    pending = 4;
    assert(debug_tick() && !pending);
    assert(!debug_capturing());
    keys("");
    assert(strstr(v.lines[9], "Triggered"));
    pending = 2;
    assert(!debug_tick() && !pending); /* Capture frozen, bus drained. */
    keys("BUA");
    debug_leave();

    debug_enter(PAGE_SERIAL);
    keys("UULDDA");
    assert(!opened && strstr(v.lines[9], "Console"));
    keys("UURDDA");
    assert(opened && debug_capturing());
    pending = 9000;
    while (pending)
        assert(debug_tick());
    keys("R");
    assert(strstr(v.lines[0], "HEX"));
    keys("LSDDDAUA");
    assert(!sent);
    keys("A");
    assert(!sent);
    keys("A");
    debug_tap_row(5);
    assert(!sent);
    keys("A");
    assert(sent == 1);
    keys("B");
    debug_tap_row(4); /* Command presets */
    debug_tap_row(1); /* Review AT */
    keys("A");
    assert(sent == 1 && !strcmp(v.title, "Serial presets")); /* Default cancel */
    tick += 25;
    keys("ADA");
    assert(sent == 2);
    keys("B");
    debug_tap_row(5);
    keys("");
    assert(!strcmp(v.title, "Byte inspector"));
    keys("BB");
    debug_tap_row(6);
    assert(debug_capturing()); /* Serial timeline keeps receiving. */
    keys("");
    assert(!strcmp(v.title, "Serial timeline") && strstr(v.lines[8], "TX"));
    keys("BB");
    debug_tap_row(7);
    assert(!strcmp(log_type, "serial-csv") && strstr((char *)log_bytes, "25,TX,41 54 0D 0A"));
    keys("B");
    unplug = true;
    assert(debug_tick() && !opened && !debug_capturing());
    keys("");
    assert(strstr(v.lines[9], "Unplugged"));
    keys("A");
    assert(!strcmp(log_type, "serial") && saved == 8192);
    for (size_t i = 0; i < saved; ++i)
        assert(log_bytes[i] == (unsigned char)(8191 - i));
    debug_leave();
    puts("Debug monitor checks passed");
    return 0;
}
