/* Read-only Modbus RTU master. One outstanding transaction, shared serial
 * settings, and a separate register range and result for each device. */
#include "modbus.h"
#include "wb_serial.h"
#include <stdio.h>
#include <string.h>

#define SET(dst, ...) snprintf((dst), sizeof(dst), __VA_ARGS__)
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
enum { PORT, BAUD, FORMAT, DEVICES, SLOT, UNIT, FUNCTION, OFFSET, QUANTITY, POLL };
enum { MAX_DEVICES = 8, MAX_REGS = 125, PER_PAGE = 8 };
static const unsigned rates[] = {1200, 2400, 4800, 9600, 19200, 38400, 57600, 115200, 230400};
static const char *const formats[] = {"8E1", "8O1", "8N1", "8N2"};

struct device {
    unsigned unit, function, offset, count;
    uint16_t value[MAX_REGS];
    bool valid;
    char status[28];
};
static struct {
    enum { SETUP, EDIT, LIVE, DETAILS } screen;
    int row, port, ports, speed, format, devices, slot, page;
    struct wb_serial_port list[16];
    struct device device[MAX_DEVICES];
    char notice[WB_COLS], digits[6];
    int cursor, width;
    unsigned minimum, maximum;

    enum { QUIET, SEND, RECEIVE } phase;
    int target;
    uint8_t request[8], response[256];
    size_t sent, used;
    uint32_t since, quiet, timeout, idle_start;
} bus;

uint16_t modbus_crc(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xffff;
    while (len--) {
        crc ^= *data++;
        for (int i = 0; i < 8; ++i)
            crc = (crc >> 1) ^ (crc & 1 ? 0xa001 : 0);
    }
    return crc;
}

static void scan(void)
{
    bus.port = 0;
    bus.ports = wb_serial_list(bus.list, COUNT(bus.list));
    if (bus.ports < 0) {
        SET(bus.notice, "%.42s", wb_serial_error());
        bus.ports = 0;
    }
    for (int i = 0; i < bus.ports; ++i)
        if (bus.list[i].available) { bus.port = i; break; }
}

bool modbus_busy(void) { return bus.screen == LIVE || bus.screen == DETAILS; }

void modbus_leave(void)
{
    if (modbus_busy()) wb_serial_close();
    bus.screen = SETUP;
}

void modbus_enter(void)
{
    modbus_leave();
    memset(&bus, 0, sizeof(bus));
    bus.speed = 3;
    bus.devices = 1;
    for (int i = 0; i < MAX_DEVICES; ++i)
        bus.device[i] = (struct device){.unit = i+1, .function = 3, .count = 4};
    scan();
}

static void start(void)
{
    const struct wb_serial_port *p = &bus.list[bus.port];
    if (!bus.ports || !p->available) {
        SET(bus.notice, "%.42s", bus.ports ? p->status : "No serial device. Start to rescan.");
        return;
    }
    const char *f = formats[bus.format];
    if (wb_serial_open_config(p->name, rates[bus.speed], f[1], f[2] - '0') < 0) {
        SET(bus.notice, "Port: %.36s", wb_serial_error());
        return;
    }
    for (int i = 0; i < bus.devices; ++i) {
        bus.device[i].valid = false;
        SET(bus.device[i].status, "Waiting");
    }
    bus.screen = LIVE;
    bus.target = 0;
    bus.phase = QUIET;
    bus.idle_start = bus.since = wb_millis();
    bus.quiet = 40; /* At least 3.5 character times even at 1200 baud. */
}

static void prepare(const struct device *d, uint32_t now)
{
    uint8_t *q = bus.request;
    q[0] = d->unit;
    q[1] = d->function;
    q[2] = d->offset >> 8;
    q[3] = d->offset & 255;
    q[4] = 0;
    q[5] = d->count;
    uint16_t crc = modbus_crc(q, 6);
    q[6] = crc & 255;
    q[7] = crc >> 8;
    bus.phase = SEND;
    bus.sent = bus.used = 0;
    bus.since = now;
    /* Include request and response wire time for slow lines and long reads. */
    bus.timeout = 600 + (13 + d->count * 2) * 12000u / rates[bus.speed];
}

static bool finish(uint32_t now, const char *error)
{
    struct device *d = &bus.device[bus.target];
    d->valid = !error;
    if (error) SET(d->status, "%s", error);
    else SET(d->status, "%u   0x%04X", d->value[0], d->value[0]);
    bus.target = (bus.target + 1) % bus.devices;
    bus.phase = QUIET;
    bus.idle_start = bus.since = now;
    bus.quiet = error ? 250 : 150;
    return true;
}

static bool disconnected(void)
{
    SET(bus.notice, "Stopped: %.33s", wb_serial_error());
    modbus_leave();
    return true;
}

bool modbus_tick(uint32_t now)
{
    if (!modbus_busy()) return false;
    struct device *d = &bus.device[bus.target];
    uint8_t *p = bus.response;
    if (bus.phase == QUIET) {
        /* Drain stale input before polling, including late timeout replies. */
        int n = wb_serial_read(p, sizeof(bus.response));
        if (n < 0) return disconnected();
        if (now - bus.idle_start >= 2000 && (n || now - bus.since < bus.quiet)) {
            SET(bus.notice, "Stopped: serial line busy");
            modbus_leave();
            return true;
        }
        if (n) { bus.since = now; return false; }
        if (now - bus.since < bus.quiet) return false;
        prepare(d, now);
    }
    if (bus.phase == SEND) {
        if (now - bus.since >= 500) return finish(now, "TX timeout");
        int n = wb_serial_write(bus.request + bus.sent, sizeof(bus.request) - bus.sent);
        if (n < 0) return disconnected();
        bus.sent += n;
        if (bus.sent < sizeof(bus.request)) return false;
        bus.phase = RECEIVE;
        bus.since = now;
    }
    int n = wb_serial_read(p + bus.used, sizeof(bus.response) - bus.used);
    if (n < 0) return disconnected();
    bus.used += n;
    if (bus.used >= 3) {
        bool exception = p[1] == (d->function | 0x80);
        if (p[0] != d->unit || (!exception && (p[1] != d->function || p[2] != d->count * 2)))
            return finish(now, "Unexpected reply");
        size_t len = exception ? 5 : 5 + 2*d->count;
        if (bus.used > len) return finish(now, "Extra data");
        if (bus.used == len) {
            if (modbus_crc(p, len - 2) != (uint16_t)(p[len-2] | p[len-1] << 8))
                return finish(now, "CRC error");
            if (exception) {
                char msg[24];
                SET(msg, "Exception 0x%02X", p[2]);
                return finish(now, msg);
            }
            for (unsigned i = 0; i < d->count; ++i)
                d->value[i] = (uint16_t)(p[3+2*i] << 8 | p[4+2*i]);
            return finish(now, NULL);
        }
    }
    return now - bus.since >= bus.timeout && finish(now, "Timeout");
}

static int cycle(int i, int change, int count)
{
    return count ? (i + change + count) % count : 0;
}

static void edit(struct device *d)
{
    unsigned value = bus.row == UNIT ? d->unit : bus.row == OFFSET ? d->offset : d->count;
    bus.minimum = bus.row == OFFSET ? 0 : 1;
    bus.maximum = bus.row == UNIT ? 247 : bus.row == OFFSET ? 65536 - d->count :
                  d->offset > 65536 - MAX_REGS ? 65536 - d->offset : MAX_REGS;
    bus.width = bus.row == OFFSET ? 5 : 3;
    bus.cursor = bus.width - 1;
    SET(bus.digits, "%0*u", bus.width, value);
    bus.screen = EDIT;
}

static void edit_key(enum key key, struct device *d)
{
    char *digit = &bus.digits[bus.cursor];
    if (key == WB_LEFT || key == WB_RIGHT)
        bus.cursor = cycle(bus.cursor, key == WB_LEFT ? -1 : 1, bus.width);
    if (key == WB_UP || key == WB_DOWN)
        *digit = '0' + cycle(*digit - '0', key == WB_UP ? 1 : -1, 10);
    if (key == WB_A) {
        unsigned value = 0;
        for (int i = 0; i < bus.width; ++i) value = value * 10 + bus.digits[i] - '0';
        if (value < bus.minimum || value > bus.maximum) {
            SET(bus.notice, "Use %u to %u", bus.minimum, bus.maximum);
            return;
        }
        if (bus.row == UNIT) d->unit = value;
        else if (bus.row == OFFSET) d->offset = value;
        else d->count = value;
        bus.screen = SETUP;
    }
}

bool modbus_key(enum key key)
{
    bus.notice[0] = 0;
    struct device *d = &bus.device[bus.slot];
    if (key == WB_B) {
        if (bus.screen == SETUP) return true;
        if (bus.screen == DETAILS) bus.screen = LIVE;
        else modbus_leave();
        return false;
    }
    int delta = key == WB_LEFT || key == WB_UP ? -1 : 1;
    if (bus.screen == EDIT) edit_key(key, d);
    else if (bus.screen == LIVE) {
        if (key == WB_A) {
            bus.screen = DETAILS;
            bus.page = 0;
        } else if (key != WB_START) bus.slot = cycle(bus.slot, delta, bus.devices);
    } else if (bus.screen == DETAILS) {
        if (key == WB_UP || key == WB_DOWN) {
            bus.slot = cycle(bus.slot, delta, bus.devices);
            bus.page = 0;
        } else if (key != WB_START)
            bus.page = cycle(bus.page, delta, (d->count + PER_PAGE - 1)/PER_PAGE);
    } else if (key == WB_START) scan();
    else if (key == WB_UP || key == WB_DOWN) bus.row = cycle(bus.row, delta, WB_ROWS);
    else switch (bus.row) {
        case PORT: bus.port = cycle(bus.port, delta, bus.ports); break;
        case BAUD: bus.speed = cycle(bus.speed, delta, COUNT(rates)); break;
        case FORMAT: bus.format = cycle(bus.format, delta, COUNT(formats)); break;
        case DEVICES:
            bus.devices = 1 + cycle(bus.devices-1, delta, MAX_DEVICES);
            if (bus.slot >= bus.devices) bus.slot = bus.devices-1;
            break;
        case SLOT: bus.slot = cycle(bus.slot, delta, bus.devices); break;
        case FUNCTION: d->function = d->function == 3 ? 4 : 3; break;
        case UNIT: case OFFSET: case QUANTITY:
            edit(d);
            if (key != WB_A) edit_key(delta > 0 ? WB_UP : WB_DOWN, d);
            break;
        case POLL: if (key == WB_A) start(); break;
    }
    return false;
}

bool modbus_tap(int row)
{
    if (row < 0 || row >= WB_ROWS) return false;
    if (bus.screen == SETUP) bus.row = row;
    else if (bus.screen == EDIT) {
        static const enum key actions[] = {WB_UP, WB_DOWN, WB_LEFT, WB_RIGHT, WB_A, WB_B};
        return row >= 4 && modbus_key(actions[row-4]);
    } else if (bus.screen == LIVE) {
        if (row >= bus.devices) return false;
        bus.slot = row;
    } else return modbus_key(row < 5 ? WB_LEFT : WB_RIGHT);
    return modbus_key(WB_A);
}

static void edit_view(struct view *v)
{
    SET(v->title, "%s", bus.row == UNIT ? "Device address" :
        bus.row == OFFSET ? "Start register" : "Register count");
    SET(v->subtitle, "Device %d    Range %u to %u", bus.slot+1, bus.minimum, bus.maximum);
    SET(v->lines[1], "  %.*s[%c]%s", bus.cursor, bus.digits, bus.digits[bus.cursor],
        bus.digits + bus.cursor + 1);
    SET(v->lines[2], "%s", bus.notice);
    SET(v->lines[4], "Increase digit");
    SET(v->lines[5], "Decrease digit");
    SET(v->lines[6], "Previous digit");
    SET(v->lines[7], "Next digit");
    SET(v->lines[8], "Apply");
    SET(v->lines[9], "Cancel");
    SET(v->hint, "Left/right Digit    Up/down Change    A Apply");
}

void modbus_view(struct view *v)
{
    const struct device *d = &bus.device[bus.slot];
    const struct wb_serial_port *p = &bus.list[bus.port];
    v->selected = -1;
    if (bus.screen == EDIT) edit_view(v);
    else if (bus.screen == LIVE) {
        SET(v->title, "Modbus RTU live");
        SET(v->subtitle, "%s    %u    %s", p->name, rates[bus.speed], formats[bus.format]);
        v->selected = bus.slot;
        for (int i = 0; i < bus.devices; ++i) {
            const struct device *item = &bus.device[i];
            SET(v->lines[i], "%03u   FC%02u   %05u    %s", item->unit, item->function,
                item->offset, item->status);
        }
        SET(v->lines[8], "Unit    Function    Start    First value");
        SET(v->lines[9], "Polling %d device%s", bus.devices, bus.devices == 1 ? "" : "s");
        SET(v->hint, "Arrows Device    A Registers    B Stop");
    } else if (bus.screen == DETAILS) {
        SET(v->title, "Unit %u   FC%02u", d->unit, d->function);
        SET(v->subtitle, "Registers   %u to %u", d->offset, d->offset + d->count - 1);
        if (!d->valid) SET(v->lines[0], "%s", d->status);
        else for (unsigned i = 0; i < PER_PAGE; ++i) {
            unsigned index = bus.page*PER_PAGE + i;
            if (index >= d->count) break;
            SET(v->lines[i], "%05u      %5u      0x%04X", d->offset+index,
                d->value[index], d->value[index]);
        }
        SET(v->lines[8], "Address   Unsigned   Hex");
        SET(v->lines[9], "Device %d / %d     Page %d / %u", bus.slot + 1, bus.devices,
            bus.page + 1, (d->count + PER_PAGE - 1) / PER_PAGE);
        SET(v->hint, "Up/down Device    Left/right Page    B Back");
    } else {
        SET(v->title, "Modbus RTU");
        SET(v->subtitle, "%s", bus.notice[0] ? bus.notice : "Read only    Zero-based register offsets");
        v->selected = bus.row;
        SET(v->lines[PORT], "Port      %s%s", bus.ports ? p->name : "No ports",
            bus.ports && !p->available ? "  Reserved" : "");
        SET(v->lines[BAUD], "Baud      %u", rates[bus.speed]);
        SET(v->lines[FORMAT], "Format    %s", formats[bus.format]);
        SET(v->lines[DEVICES], "Devices   %d", bus.devices);
        SET(v->lines[SLOT], "Configure device   %d / %d", bus.slot+1, bus.devices);
        SET(v->lines[UNIT], "Device address     %u", d->unit);
        SET(v->lines[FUNCTION], "Function   %02u  %s", d->function,
            d->function == 3 ? "Holding registers" : "Input registers");
        SET(v->lines[OFFSET], "Start register     %u", d->offset);
        SET(v->lines[QUANTITY], "Register count     %u", d->count);
        SET(v->lines[POLL], "Start polling");
        SET(v->hint, "Left/right Change   A Select   Start Rescan");
    }
}
