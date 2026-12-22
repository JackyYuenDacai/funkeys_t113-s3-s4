/* A dedicated capture session owns both nonblocking ports while recording.
 * Store bytes as hex so line breaks, NULs and arbitrary UART data round-trip. */
#include "recorder.h"
#include "record_storage.h"
#include "wb_can.h"
#include "wb_serial.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define SET(dst, ...) snprintf((dst), sizeof(dst), __VA_ARGS__)

enum { PORTS = 16, CAN_BUDGET = 256, SERIAL_BUDGET = 4, SERIAL_BLOCK = 16 };
enum { BEGIN, CAN_PORT, SERIAL_PORT, BAUD, ROTATE, RESCAN, SETUP_ROWS };
static const unsigned baud[] = {9600, 19200, 38400, 57600, 115200, 230400};
static const unsigned mib[] = {1, 2, 8, 32};
static const char header[] =
    "elapsed_ms,unix_s,source,port,rate,can_time,id,extended,rtr,len,data_hex,bookmark\n";

static struct {
    struct wb_can_link links[PORTS];
    struct wb_serial_port ports[PORTS];
    int link_count, port_count, can, serial; /* Index zero means off. */
    int fd, row, speed, size;
    bool active, serial_open;
    uint32_t last_tick, last_flush, last_draw;
    unsigned long long elapsed, frames, bytes;
    unsigned marks, parts;
    char can_name[16], filename[WB_COLS], notice[WB_COLS];
} r;

static void scan(void)
{
    r.can = r.serial = 0;
    r.notice[0] = 0;
    r.link_count = wb_can_list(r.links, PORTS);
    r.port_count = wb_serial_list(r.ports, PORTS);
    if (r.link_count < 0) {
        SET(r.notice, "CAN scan: %.28s", strerror(-r.link_count));
        r.link_count = 0;
    }
    if (r.port_count < 0) {
        SET(r.notice, "Serial scan: %.25s", wb_serial_error());
        r.port_count = 0;
    }
    for (int i = 0; i < r.link_count; i++)
        if (r.links[i].up) { r.can = i + 1; break; }
    for (int i = 0; i < r.port_count; i++)
        if (r.ports[i].available) { r.serial = i + 1; break; }
}

void recorder_enter(void)
{
    recorder_leave();
    memset(&r, 0, sizeof(r));
    r.fd = -1;
    r.speed = 4;
    r.size = 1;
    scan();
}

bool recorder_busy(void) { return r.active; }

static void release_ports(void)
{
    if (r.fd >= 0) close(r.fd);
    if (r.serial_open) wb_serial_close();
    r.fd = -1;
    r.serial_open = false;
}

static void start(void)
{
    if (!r.can && !r.serial) {
        SET(r.notice, "Select a CAN or serial port");
        return;
    }
    if (r.can) {
        const struct wb_can_link *link = &r.links[r.can - 1];
        if (!link->up) {
            SET(r.notice, "Link down. Start it in CAN Debug");
            return;
        }
        r.fd = wb_can_open(link);
        if (r.fd < 0) {
            SET(r.notice, "CAN: %.32s", strerror(-r.fd));
            return;
        }
        /* Interface names are arbitrary. Keep the CSV field plain text. */
        SET(r.can_name, "%s", link->name);
        for (char *p = r.can_name; *p; p++)
            if (!strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.", *p))
                *p = '_';
    }
    if (r.serial) {
        const struct wb_serial_port *port = &r.ports[r.serial - 1];
        if (!port->available || wb_serial_open(port->name, baud[r.speed]) < 0) {
            SET(r.notice, "Serial: %.30s", port->available ? wb_serial_error() : port->status);
            release_ports();
            return;
        }
        r.serial_open = true;
    }
    int rc = record_storage_open(header, mib[r.size] * 1024u * 1024u);
    if (rc < 0) {
        release_ports();
        SET(r.notice, "SD: %.34s", strerror(-rc));
        return;
    }
    r.active = true;
    r.row = 0;
    r.frames = r.bytes = r.elapsed = 0;
    r.marks = 0;
    r.last_tick = r.last_flush = r.last_draw = wb_millis();
    r.notice[0] = 0;
}

static void finish(int rc)
{
    release_ports();
    r.parts = record_storage_parts();
    SET(r.filename, "%s", record_storage_name());
    int closed = record_storage_close();
    if (closed < 0) rc = closed;
    if (rc < 0) SET(r.notice, "SD error: %.29s", strerror(-rc));
    else if (!r.notice[0]) SET(r.notice, "Saved %u CSV part%s", r.parts, r.parts == 1 ? "" : "s");
    r.active = false;
    r.row = 0;
}

static void hex(char *out, const unsigned char *bytes, unsigned len)
{
    static const char digits[] = "0123456789ABCDEF";
    for (unsigned i = 0; i < len; i++) {
        *out++ = digits[bytes[i] >> 4];
        *out++ = digits[bytes[i] & 15];
    }
    *out = 0;
}

/* The log preview reads at most 127 bytes per CSV record. */
static bool emit(const char *line, int n)
{
    int rc = n <= 0 || n > 127 ? -EOVERFLOW : record_storage_write(line, (size_t)n);
    if (rc < 0) finish(rc);
    return rc == 0;
}

/* Both streams share a monotonic delivery clock. Accumulate deltas to survive
 * the 32-bit tick rollover. can_time also retains the kernel's RX timestamp. */
static bool capture(uint32_t now)
{
    r.elapsed += now - r.last_tick;
    r.last_tick = now;
    long long wall = (long long)time(NULL);
    char line[160], data[2*SERIAL_BLOCK+1];
    bool saturated = false;
    for (int i = 0; r.fd >= 0 && i < CAN_BUDGET; i++) {
        struct wb_can_frame f;
        int rc = wb_can_read(r.fd, &f);
        if (rc < 0) {
            SET(r.notice, "Stopped CAN: %.26s", strerror(-rc));
            finish(0);
            return false;
        }
        if (!rc) break;
        hex(data, f.data, f.rtr ? 0 : f.len);
        int n = SET(line, "%llu,%lld,CAN,%s,%u,%s,0x%X,%d,%d,%u,%s,\n",
                    r.elapsed, wall, r.can_name, r.links[r.can-1].bitrate, f.time,
                    f.id, f.extended, f.rtr, f.len, data);
        if (!emit(line, n)) return false;
        r.frames++;
        if (i == CAN_BUDGET - 1) saturated = true;
    }
    for (int i = 0; r.serial_open && i < SERIAL_BUDGET; i++) {
        unsigned char bytes[512];
        int rc = wb_serial_read(bytes, sizeof(bytes));
        if (rc < 0) {
            SET(r.notice, "Stopped serial: %.23s", wb_serial_error());
            finish(0);
            return false;
        }
        if (!rc) break;
        for (int pos = 0; pos < rc; pos += SERIAL_BLOCK) {
            unsigned len = rc - pos < SERIAL_BLOCK ? rc - pos : SERIAL_BLOCK;
            hex(data, bytes + pos, len);
            int n = SET(line, "%llu,%lld,SERIAL,%s,%u,,,,,%u,%s,\n",
                        r.elapsed, wall, r.ports[r.serial-1].name, baud[r.speed], len, data);
            if (!emit(line, n)) return false;
            r.bytes += len;
        }
        if (i == SERIAL_BUDGET - 1) saturated = true;
    }
    return saturated;
}

static void flush(uint32_t now)
{
    int rc = record_storage_flush();
    if (rc < 0) finish(rc);
    r.last_flush = now;
}

bool recorder_tick(uint32_t now_ms)
{
    if (!r.active) return false;
    capture(now_ms);
    if (r.active && now_ms - r.last_flush >= 1000) flush(now_ms);
    if (r.active && now_ms - r.last_draw < 250) return false;
    r.last_draw = now_ms;
    return true;
}

static void mark(void)
{
    uint32_t now = wb_millis();
    capture(now);
    if (!r.active) return;
    char line[128];
    int n = SET(line, "%llu,%lld,MARK,,,,,,,,,%u\n", r.elapsed, (long long)time(NULL), r.marks + 1);
    if (emit(line, n)) {
        r.marks++;
        flush(now);
    }
}

void recorder_leave(void)
{
    if (!r.active) return;
    /* Drain queued traffic without hanging on a continuously busy bus. */
    bool more = true;
    for (int i = 0; i < 4 && more; i++) more = capture(wb_millis());
    if (!r.active) return;
    if (more) SET(r.notice, "Saved. Stop drain limit reached");
    finish(0);
}

static int cycle(int index, int count, int step)
{
    return (index + count + step) % count;
}

bool recorder_key(enum key key)
{
    if (key == WB_B) {
        if (!r.active) return true;
        recorder_leave();
    } else if (key == WB_UP || key == WB_DOWN) {
        r.row = cycle(r.row, r.active ? 2 : SETUP_ROWS, key == WB_UP ? -1 : 1);
    } else if (r.active) {
        if (key == WB_START || (key == WB_A && !r.row)) mark();
        else if (key == WB_A) recorder_leave();
    } else if (key == WB_A || key == WB_LEFT || key == WB_RIGHT) {
        int delta = key == WB_LEFT ? -1 : 1;
        r.notice[0] = 0;
        switch (r.row) {
        case BEGIN: if (key == WB_A) start(); break;
        case CAN_PORT: r.can = cycle(r.can, r.link_count + 1, delta); break;
        case SERIAL_PORT: r.serial = cycle(r.serial, r.port_count + 1, delta); break;
        case BAUD: r.speed = cycle(r.speed, COUNT(baud), delta); break;
        case ROTATE: r.size = cycle(r.size, COUNT(mib), delta); break;
        case RESCAN: if (key == WB_A) scan(); break;
        }
    }
    return false;
}

bool recorder_tap(int row)
{
    if (row >= 0 && row < (r.active ? 2 : SETUP_ROWS)) {
        r.row = row;
        return recorder_key(WB_A);
    }
    return false;
}

void recorder_view(struct view *v)
{
    const struct wb_can_link *link = r.can ? &r.links[r.can-1] : NULL;
    const struct wb_serial_port *port = r.serial ? &r.ports[r.serial-1] : NULL;
    SET(v->title, "Data recorder");
    v->selected = r.row;
    if (r.active) {
        unsigned long long s = r.elapsed / 1000;
        SET(v->subtitle, "Recording   %02llu:%02llu:%02llu", s / 3600, s / 60 % 60, s % 60);
        SET(v->lines[0], "Add bookmark");
        SET(v->lines[1], "Stop recording");
        SET(v->lines[2], "CAN      %s", link ? r.can_name : "Off");
        SET(v->lines[3], "Serial   %s", port ? port->name : "Off");
        SET(v->lines[4], "Frames   %llu", r.frames);
        SET(v->lines[5], "Bytes    %llu", r.bytes);
        SET(v->lines[6], "Bookmarks   %u", r.marks);
        SET(v->lines[7], "Part %u    Rotate at %u MiB", record_storage_parts(), mib[r.size]);
        SET(v->lines[8], "%s", record_storage_name());
        SET(v->lines[9], "Leaving this page stops capture");
        SET(v->hint, "Start  Bookmark     B  Stop");
    } else {
        SET(v->subtitle, "Continuous CSV   /mnt/FunKey/workbench/logs");
        SET(v->lines[0], "Start recording");
        SET(v->lines[1], "CAN      %s%s", link ? link->name : "Off", link && !link->up ? "  Down" : "");
        SET(v->lines[2], "Serial   %s", port ? port->name : "Off");
        SET(v->lines[3], "Baud     %u  8N1", baud[r.speed]);
        SET(v->lines[4], "Rotate   %u MiB", mib[r.size]);
        SET(v->lines[5], "Rescan ports");
        if (port && !port->available) SET(v->lines[6], "Reserved  %.28s", port->status);
        else if (!link && !port) SET(v->lines[6], "Turn on at least one input");
        else if (link && !link->up) SET(v->lines[6], "Bring link up in CAN Debug");
        else SET(v->lines[6], "Receive only");
        if (r.filename[0]) {
            SET(v->lines[7], "Parts %u    Bookmarks %u", r.parts, r.marks);
            SET(v->lines[8], "%s", r.filename);
        }
        SET(v->lines[9], "%s", r.notice);
        SET(v->hint, "Left/Right  Change     A  Select     B  Back");
    }
}
