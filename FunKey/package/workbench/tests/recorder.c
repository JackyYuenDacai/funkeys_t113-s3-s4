/* No hardware or filesystem access. Check data and failure paths at the
 * same adapter/storage boundaries used by the real recorder. */
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "recorder.h"
#include "record_storage.h"
#include "wb_can.h"
#include "wb_serial.h"

static uint32_t now;
static int frames, bytes, written, flushes, can_opens;
static bool serial, opened, unplug, full, no_sd, flush_fault, close_fault;
static unsigned rate;
static size_t limit;
static char rows[8][128];
static struct view v;

uint32_t wb_millis(void) { return now; }

int wb_can_list(struct wb_can_link *links, size_t cap)
{
    assert(cap >= 2);
    links[0] = (struct wb_can_link){"can1", 3, 0, false, false, true};
    links[1] = (struct wb_can_link){"can0", 2, 500000, true, true, true};
    return 2;
}

int wb_can_open(const struct wb_can_link *link)
{
    assert(link->up && link->index == 2);
    can_opens++;
    return dup(1);
}

int wb_can_read(int fd, struct wb_can_frame *f)
{
    assert(fd >= 0);
    if (frames < 0) return -EIO;
    if (!frames) return 0;
    frames--;
    *f = (struct wb_can_frame){.id = 0x1fffffff, .extended = true, .len = 3,
        .rtr = frames == 0, .data = {0, 255, 42}, .time = "11:22:33.456"};
    return 1;
}

int wb_serial_list(struct wb_serial_port *ports, size_t cap)
{
    assert(cap >= 2);
    ports[0] = (struct wb_serial_port){"ttyS0", "Boot console", false};
    ports[1] = (struct wb_serial_port){"ttyUSB1", "Available", true};
    return 2;
}

int wb_serial_open(const char *name, unsigned speed)
{
    assert(!strcmp(name, "ttyUSB1") && !serial);
    serial = true;
    rate = speed;
    return 0;
}

void wb_serial_close(void) { serial = false; }
const char *wb_serial_error(void) { return "Unplugged"; }

int wb_serial_read(void *buf, size_t size)
{
    assert(serial);
    if (unplug) return -1;
    int n = bytes < (int)size ? bytes : (int)size;
    for (int i = 0; i < n; i++) ((unsigned char *)buf)[i] = (unsigned char)i;
    bytes -= n;
    return n;
}

int record_storage_open(const char *header, size_t rotate_bytes)
{
    assert(!opened && !strncmp(header, "elapsed_ms,unix_s,", 18));
    if (no_sd) return -ENODEV;
    limit = rotate_bytes;
    written = flushes = 0;
    opened = true;
    return 0;
}

int record_storage_write(const char *row, size_t len)
{
    assert(opened && len && len < 128 && strlen(row) == len && row[len-1] == '\n');
    if (full) return -ENOSPC;
    unsigned commas = 0;
    for (size_t i = 0; i < len; i++) commas += row[i] == ',';
    assert(commas == 11);
    if (written < 8) memcpy(rows[written], row, len + 1);
    written++;
    return 0;
}

int record_storage_flush(void) { assert(opened); flushes++; return flush_fault ? -EIO : 0; }
int record_storage_close(void) { assert(opened); opened = false; return close_fault ? -EIO : 0; }
const char *record_storage_name(void) { return "20260701-120000-000-rec-000001.csv"; }
unsigned record_storage_parts(void) { return 1; }

static void check_status(const char *text)
{
    assert(!recorder_busy() && !serial && !opened);
    recorder_view(&v);
    assert(strstr(v.lines[9], text));
}

int main(void)
{
    now = UINT32_MAX - 200;
    recorder_enter();
    recorder_view(&v);
    assert(strstr(v.lines[1], "can0") && strstr(v.lines[2], "ttyUSB1"));
    assert(!recorder_key(WB_A) && recorder_busy() && opened && serial);
    assert(limit == 2u*1024*1024 && rate == 115200);
    frames = 2;
    bytes = 17;
    now += 1000;
    assert(recorder_tick(now) && written == 4 && flushes == 1);
    assert(!strncmp(rows[0], "1000,", 5));
    assert(strstr(rows[0], ",CAN,can0,500000,11:22:33.456,0x1FFFFFFF,1,0,3,00FF2A,"));
    assert(strstr(rows[1], ",1,1,3,,\n"));
    assert(strstr(rows[2], ",SERIAL,ttyUSB1,115200,,,,,16,000102030405060708090A0B0C0D0E0F,"));
    assert(strstr(rows[3], ",1,10,\n"));
    now += 50;
    recorder_key(WB_START);
    recorder_tap(0);
    assert(!strncmp(rows[4], "1050,", 5) && strstr(rows[4], ",MARK,,,,,,,,,1\n"));
    assert(strstr(rows[5], ",MARK,,,,,,,,,2\n") && flushes == 3);
    frames = bytes = 1;
    assert(!recorder_key(WB_B) && written == 8); /* Drain both on stop. */
    check_status("Saved");
    assert(strstr(v.lines[7], "Bookmarks 2") && strstr(v.lines[8], "rec-000001.csv"));
    assert(recorder_key(WB_B));

    recorder_tap(1); /* CAN off */
    recorder_tap(3);
    recorder_tap(4);
    recorder_tap(0);
    assert(serial && can_opens == 1 && rate == 230400 && limit == 8u*1024*1024);
    unplug = true;
    assert(recorder_tick(now));
    check_status("Unplugged");
    unplug = false;
    recorder_tap(2); /* Both off */
    recorder_tap(0);
    check_status("Select");
    recorder_tap(1); /* Down link */
    recorder_tap(0);
    check_status("Link down");
    recorder_tap(1);
    recorder_tap(0);
    assert(!serial && recorder_busy());
    frames = -1;
    assert(recorder_tick(now));
    check_status("Stopped CAN");
    frames = 0;
    recorder_tap(2); /* Reserved UART */
    recorder_tap(0);
    check_status("Boot console");
    recorder_tap(5);
    no_sd = true;
    recorder_tap(0);
    check_status("SD:");
    no_sd = false;
    recorder_tap(0);
    full = true;
    frames = 1;
    assert(recorder_tick(now));
    check_status("SD error");
    full = false;
    recorder_tap(0);
    flush_fault = true;
    recorder_key(WB_START);
    check_status("SD error");
    flush_fault = false;
    recorder_tap(0);
    close_fault = true;
    recorder_tap(1);
    check_status("SD error");
    close_fault = false;

    /* Busy inputs get independent budgets. Even a full bus must not keep
     * a Home shortcut or power-off from closing and syncing the file. */
    recorder_tap(0);
    frames = bytes = 10000;
    recorder_tick(now);
    assert(frames == 10000 - 256 && bytes == 10000 - 2048);
    recorder_leave();
    check_status("drain limit");
    recorder_leave();
    puts("Recorder tests passed");
    return 0;
}
