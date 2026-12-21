/* Nonblocking CAN and serial monitors. Only the UI thread owns the ports. */
#include "wb.h"
#include "wb_can.h"
#include "wb_serial.h"
#include "analyzer.h"
#include "terminal.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
#define SET(dst, ...) snprintf((dst), sizeof(dst), __VA_ARGS__)

enum screen { SETUP, START_CAN, LIVE, MENU, FILTER, TX, CONFIRM_TX, ANALYZER, TERMINAL };
enum { PORTS = 16, FRAMES = 256, BYTES = WB_SERIAL_BYTES, ROWS = WB_ROWS - 2 };
static const unsigned bitrates[] = { 125000, 250000, 500000, 1000000 };
static const unsigned bauds[] = { 9600, 19200, 38400, 57600, 115200, 230400 };

static struct {
    bool can, connected, paused, hex, preset;
    enum screen screen;
    uint32_t opened, last_rate;
    int port, count, speed, fd, row, filter, scroll;
    struct wb_serial_port serial[PORTS];
    struct wb_can_link links[PORTS];
    char session[64], notice[WB_COLS];
    unsigned edit;
    int cursor;
    unsigned char tx[8];
    int used, head;
    unsigned long long total;
    union {
        struct wb_can_frame frame[FRAMES];
        unsigned char byte[BYTES];
    } ring;
} d;

static int wrap(int n, int size)
{
    return size ? (n + size) % size : 0;
}

static void setup(void)
{
    d.screen = SETUP;
    d.port = 0;
    d.count = d.can ? wb_can_list(d.links, PORTS) : wb_serial_list(d.serial, PORTS);
    if (d.count < 0) {
        SET(d.notice, "%s", d.can ? strerror(-d.count) : wb_serial_error());
        d.count = 0;
    }
    for (int i = 0; i < d.count; i++) {
        if (d.can ? d.links[i].up : d.serial[i].available) {
            d.port = i;
            break;
        }
    }
    d.row = d.count ? 2 : 3;
}

void debug_enter(enum page page)
{
    memset(&d, 0, sizeof(d));
    d.can = page == PAGE_CAN;
    d.speed = d.can ? 2 : 4;
    d.fd = -1;
    setup();
}

void debug_leave(void)
{
    if (d.connected) {
        if (d.can)
            close(d.fd);
        else
            wb_serial_close();
    }
    d.connected = false;
    d.fd = -1;
}

static void connect_port(void)
{
    if (!d.count) {
        setup();
        return;
    }
    if (d.can) {
        struct wb_can_link *link = &d.links[d.port];
        if (!link->up) {
            if (link->configurable) {
                d.screen = START_CAN;
                d.row = 0;
            } else {
                SET(d.notice, "Link down. Configure it externally.");
            }
            return;
        }
        d.fd = wb_can_open(link);
        if (d.fd < 0) {
            SET(d.notice, "Open: %s", strerror(-d.fd));
            return;
        }
        char rate[20] = "";
        if (link->bitrate)
            SET(rate, "%u bit/s  ", link->bitrate);
        SET(d.session, "%s  %s%s", link->name, rate, link->listen_only ? "Listen only" : "Monitor");
    } else {
        const struct wb_serial_port *p = &d.serial[d.port];
        if (!p->available) {
            SET(d.notice, "%s", p->status);
            return;
        }
        if (wb_serial_open(p->name, bauds[d.speed]) < 0) {
            SET(d.notice, "%s", wb_serial_error());
            return;
        }
        SET(d.session, "%s  %u 8N1", p->name, bauds[d.speed]);
    }
    d.connected = true;
    d.paused = false;
    d.opened = wb_millis();
    if (d.can) analyzer_reset();
    else terminal_reset();
    d.filter = -1;
    d.scroll = d.head = d.used = 0;
    d.total = 0;
    d.screen = LIVE;
}

static void start_link(void)
{
    const unsigned index = d.links[d.port].index;
    int rc = wb_can_start(&d.links[d.port], bitrates[d.speed]);
    setup();
    if (rc < 0) {
        SET(d.notice, "Start: %s", strerror(-rc));
        return;
    }
    for (int i = 0; i < d.count; i++) {
        if (d.links[i].index == index && d.links[i].up) {
            d.port = i;
            connect_port();
            return;
        }
    }
    SET(d.notice, "Link unavailable. Rescan ports.");
}

static void advance(int count, int capacity)
{
    d.head = (d.head + count) % capacity;
    d.total += count;
    d.used += count;
    if (d.used > capacity)
        d.used = capacity;
}

bool debug_capturing(void)
{
    return d.connected && !d.paused;
}

bool debug_tick(void)
{
    if (!d.connected)
        return false;

    /* Drain while paused so resuming never replays a stale driver queue.
     * Bound work per pass to keep keys responsive on busy buses. */
    uint32_t now = wb_millis();
    bool changed = false;
    if (d.screen == ANALYZER && now - d.last_rate >= 200) {
        d.last_rate = now;
        changed = true;
    }
    for (int n = 0; n < (d.can ? 256 : 4); n++) {
        int rc;
        if (d.can) {
            struct wb_can_frame f;
            rc = wb_can_read(d.fd, &f);
            if (rc > 0 && !d.paused) {
                d.ring.frame[d.head] = f;
                advance(1, FRAMES);
                if (analyzer_push(&f, now)) {
                    d.paused = true;
                    d.scroll = 0;
                    d.screen = LIVE;
                    SET(d.notice, "Triggered on %.8s   A Resume   B Menu", f.ident);
                }
                changed = true;
            }
        } else {
            unsigned char data[512];
            rc = wb_serial_read(data, sizeof(data));
            if (rc > 0 && !d.paused) {
                terminal_log(false, data, (size_t)rc, now - d.opened);
                int first = rc < BYTES - d.head ? rc : BYTES - d.head;
                memcpy(d.ring.byte + d.head, data, first);
                memcpy(d.ring.byte, data + first, rc - first);
                advance(rc, BYTES);
                changed = true;
            }
        }
        if (rc < 0) {
            SET(d.notice, "RX: %s", d.can ? strerror(-rc) : wb_serial_error());
            debug_leave();
            d.screen = LIVE;
            return true;
        }
        if (!rc)
            break;
    }
    return changed && (d.screen == LIVE || d.screen == ANALYZER || d.screen == TERMINAL);
}

static const struct wb_can_frame *frame_at(int n)
{
    return &d.ring.frame[wrap(d.head - d.used + n, FRAMES)];
}

static unsigned char byte_at(int n)
{
    return d.ring.byte[wrap(d.head - d.used + n, BYTES)];
}

static void save(bool csv)
{
    static char data[TERMINAL_EXPORT_CAP];
    _Static_assert(sizeof(data) >= (FRAMES + 1) * 96 && sizeof(data) >= BYTES, "capture must fit");
    size_t len = 0;
    if (d.can && d.used) {
        for (int i = csv ? -1 : 0; i < d.used; ++i) {
            const struct wb_can_frame *f = i < 0 ? NULL : frame_at(i);
            size_t avail = sizeof(data) - len;
            int n = csv ? analyzer_csv(f, data + len, avail) :
                snprintf(data + len, avail, "%-12.12s %8.8s %.23s\n", f->time, f->ident, f->bytes);
            if (n <= 0 || (size_t)n >= avail) {
                SET(d.notice, "Could not format capture");
                return;
            }
            len += n;
        }
    } else if (!d.can && csv) {
        len = terminal_export(data, sizeof(data));
    } else if (!d.can) {
        for (int i = 0; i < d.used; i++) data[len++] = (char)byte_at(i);
    }
    if (!len) { SET(d.notice, "Capture is empty"); return; }
    const char *format = d.can ? (csv ? "can-csv" : "can") : (csv ? "serial-csv" : "serial");
    int rc = wb_save_log(format, data, len);
    if (rc < 0)
        SET(d.notice, "Save: %s", strerror(-rc));
    else if (csv)
        SET(d.notice, "CSV saved in Logs   %u bytes", (unsigned)len);
    else
        SET(d.notice, "Saved last %d %s", d.used, d.can ? "frames" : "bytes");
}

static void set_filter(int id)
{
    int rc = wb_can_filter(d.fd, id);
    if (rc < 0)
        SET(d.notice, "Filter: %s", strerror(-rc));
    else {
        d.filter = id;
        d.screen = LIVE;
    }
}

static void toggle_pause(void)
{
    d.paused = !d.paused;
    d.scroll = 0;
    d.screen = LIVE;
}

static void change_mode(void)
{
    if (d.can) {
        d.edit = d.filter < 0 ? 0 : (unsigned)d.filter;
        d.cursor = 7;
        d.screen = FILTER;
    } else {
        d.hex = !d.hex;
        d.scroll = 0;
        d.screen = LIVE;
    }
}

/* Save and Disconnect stay two and one steps above Return on both monitors. */
static int menu_rows(void) { return d.can ? 9 : 10; }

static void menu_action(void)
{
    if (d.row == menu_rows() - 1) { debug_leave(); setup(); return; }
    if (d.row == menu_rows() - 2) { save(false); return; }
    if (d.row == menu_rows() - 3) { save(true); return; }
    if (!d.connected && (d.row == 1 || d.row == 3 || (d.can ? d.row == 2 || d.row == 5 : d.row == 4))) {
        SET(d.notice, "Open the port first");
        return;
    }
    switch (d.row) {
    case 0: d.screen = LIVE; break;
    case 1: toggle_pause(); break;
    case 2: change_mode(); break;
    case 3:
        if (d.can) {
            set_filter(-1);
        } else if (d.paused) {
            SET(d.notice, "Resume capture before sending");
        } else {
            d.screen = TX;
            d.preset = false;
            d.cursor = 0;
            memset(d.tx, 0, sizeof(d.tx));
        }
        break;
    case 4:
    case 5:
    case 6:
        if (d.can) {
            analyzer_open(d.row == 5);
            d.screen = ANALYZER;
        } else if (d.row == 4 && d.paused) {
            SET(d.notice, "Resume capture before sending");
        } else {
            terminal_open(d.row == 4 ? TERMINAL_PRESETS : d.row == 5 ? TERMINAL_DECODE : TERMINAL_LOG);
            d.screen = TERMINAL;
        }
        break;
    }
}

static void terminal_action(int bytes)
{
    if (bytes < 0) d.screen = LIVE;
    else if (bytes > 0 && bytes <= (int)sizeof(d.tx)) {
        d.cursor = 2 * bytes - 1;
        d.row = 0;
        d.preset = true;
        d.screen = CONFIRM_TX;
    }
}

static void send_bytes(void)
{
    int want = 1 + d.cursor / 2;
    int written = wb_serial_write(d.tx, want);
    d.screen = LIVE;
    if (written < 0) {
        SET(d.notice, "TX: %s", wb_serial_error());
        debug_leave();
    } else {
        if (written > 0 && written <= want)
            terminal_log(true, d.tx, (size_t)written, wb_millis() - d.opened);
        SET(d.notice, "TX: %d of %d bytes written", written, want);
    }
}

static void edit_hex(enum key k, int step)
{
    bool filter = d.screen == FILTER;
    if (k == WB_B) {
        d.screen = LIVE;
    } else if (k == WB_A) {
        if (filter)
            set_filter((int)d.edit);
        else {
            d.screen = CONFIRM_TX;
            d.row = 0;
        }
    } else if (k == WB_LEFT || k == WB_RIGHT) {
        d.cursor = wrap(d.cursor + step, filter ? 8 : 16);
    } else if (k == WB_UP || k == WB_DOWN) {
        unsigned value = filter ? d.edit : d.tx[d.cursor / 2];
        int shift = 4 * (filter ? 7 - d.cursor : 1 - d.cursor % 2);
        unsigned mask = filter && !d.cursor ? 1 : 15;
        unsigned digit = ((value >> shift) - step) & mask;
        value = (value & ~(mask << shift)) | (digit << shift);
        if (filter)
            d.edit = value;
        else
            d.tx[d.cursor / 2] = (unsigned char)value;
    }
}

void debug_tap_row(int row)
{
    if (row < 0) return;
    if (d.screen == TERMINAL) { terminal_action(terminal_tap(row, d.tx)); return; }
    if (d.screen == ANALYZER) { if (analyzer_tap(row)) d.screen = LIVE; return; }
    if ((d.screen == SETUP && row < (d.used ? 5 : 4)) ||
        (d.screen == MENU && row < menu_rows())) {
        d.row = row;
        debug_key(WB_A);
    } else if ((d.screen == START_CAN || d.screen == CONFIRM_TX) && (row == 4 || row == 5)) {
        /* A separate A press is required even when the row was tapped. */
        d.row = row - 4;
    }
}

void debug_key(enum key k)
{
    int step = k == WB_UP || k == WB_LEFT ? -1 : 1;
    bool vertical = k == WB_UP || k == WB_DOWN;
    bool horizontal = k == WB_LEFT || k == WB_RIGHT;
    d.notice[0] = '\0';
    switch (d.screen) {
    case ANALYZER:
        if (analyzer_key(k)) d.screen = LIVE;
        break;
    case TERMINAL:
        terminal_action(terminal_key(k, d.tx));
        break;
    case SETUP:
        if (k == WB_B) {
            wb_home();
        } else if (vertical) {
            d.row = wrap(d.row + step, d.used ? 5 : 4);
        } else if (horizontal || k == WB_A) {
            if (d.row == 0)
                d.port = wrap(d.port + step, d.count);
            else if (d.row == 1 && (!d.can || !d.links[d.port].up))
                d.speed = wrap(d.speed + step, d.can ? COUNT(bitrates) : COUNT(bauds));
            else if (k == WB_A && d.row == 2)
                connect_port();
            else if (k == WB_A && d.row == 3)
                setup();
            else if (k == WB_A && d.row == 4)
                d.screen = LIVE;
        }
        break;
    case START_CAN:
    case CONFIRM_TX:
        if (vertical || horizontal)
            d.row ^= 1;
        else if (k == WB_B || (k == WB_A && !d.row)) {
            d.screen = d.screen == START_CAN ? SETUP : d.preset ? TERMINAL : TX;
            d.row = 2;
        } else if (k == WB_A) {
            if (d.screen == START_CAN)
                start_link();
            else
                send_bytes();
        }
        break;
    case LIVE:
        if (k == WB_B || k == WB_START) {
            if (d.connected || k == WB_START) {
                d.screen = MENU;
                d.row = 0;
            } else {
                setup();
            }
        } else if (k == WB_A) {
            if (d.connected)
                toggle_pause();
            else
                save(false);
        } else if (vertical && (d.paused || !d.connected)) {
            d.scroll -= step;
            if (d.scroll < 0)
                d.scroll = 0;
        } else if (horizontal && (d.connected || !d.can)) {
            change_mode();
        }
        break;
    case MENU:
        if (k == WB_B || k == WB_START)
            d.screen = LIVE;
        else if (vertical)
            d.row = wrap(d.row + step, menu_rows());
        else if (k == WB_A)
            menu_action();
        break;
    case FILTER:
    case TX:
        edit_hex(k, step);
        break;
    }
}

static void setup_view(struct view *v)
{
    const struct wb_can_link *link = &d.links[d.port];
    const struct wb_serial_port *port = &d.serial[d.port];
    SET(v->subtitle, "Port setup");
    if (d.count)
        SET(v->lines[0], "Port     < %s >  %d/%d", d.can ? link->name : port->name,
            d.port + 1, d.count);
    else
        SET(v->lines[0], "No %s ports found", d.can ? "CAN" : "serial");
    if (d.can) {
        if (d.count && link->up) {
            if (link->bitrate)
                SET(v->lines[1], "Rate       %u bit/s (active)", link->bitrate);
            else
                SET(v->lines[1], "Rate       Driver managed");
            SET(v->lines[6], "Link up: %s", link->listen_only ? "listen only" : "normal mode");
            SET(v->lines[7], "Monitoring keeps the current bus mode.");
        } else {
            SET(v->lines[1], "Rate     < %u kbit/s >", bitrates[d.speed] / 1000);
            if (d.count)
                SET(v->lines[6], "Link down");
        }
    } else {
        SET(v->lines[1], "Baud     < %u >  8N1", bauds[d.speed]);
        if (d.count)
            SET(v->lines[6], "%s", port->status);
    }
    SET(v->lines[2], "Open monitor");
    SET(v->lines[3], "Rescan ports");
    if (d.used) {
        SET(v->lines[4], "Last capture: %.29s", d.session);
        SET(v->lines[8], "Opening a port replaces this capture.");
    }
    v->selected = d.row;
    SET(v->hint, "< > Change     A Select     B Home");
}

/* Render ASCII as a terminal-like transcript. Binary bytes remain intact
 * in the circular buffer for hex display and export. */
static int next_text(int pos, char *line)
{
    int n = 0;
    while (pos < d.used) {
        unsigned char ch = byte_at(pos++);
        if (ch == '\r' || ch == '\n') {
            if (ch == '\r' && pos < d.used && byte_at(pos) == '\n')
                pos++;
            break;
        }
        if (n == 40) {
            pos--;
            break;
        }
        if (line)
            line[n] = ch >= 32 && ch <= 126 ? (char)ch : '.';
        n++;
    }
    if (line)
        line[n] = '\0';
    return pos;
}

static void live_view(struct view *v)
{
    int rows = 0;
    if (d.can)
        rows = d.used;
    else if (d.hex)
        rows = (d.used + 9) / 10;
    else
        for (int i = 0; i < d.used; i = next_text(i, NULL))
            rows++;

    int limit = rows > ROWS ? rows - ROWS : 0;
    if (d.scroll > limit)
        d.scroll = limit;
    int first = limit - d.scroll;
    if (d.can) {
        SET(v->lines[0], "TIME            ID DATA");
        for (int i = 0; i < ROWS && first + i < rows; i++) {
            const struct wb_can_frame *f = frame_at(first + i);
            SET(v->lines[i + 1], "%-9.9s %8.8s %.23s", f->time + 3, f->ident, f->bytes);
        }
    } else if (d.hex) {
        SET(v->lines[0], "OFFSET    HEX");
        for (int i = 0; i < ROWS && first + i < rows; i++) {
            int start = (first + i) * 10;
            char *p = v->lines[i + 1];
            snprintf(p, 11, "%08X  ", (unsigned)(d.total - d.used + start));
            for (int j = 0; j < 10 && start + j < d.used; j++)
                snprintf(p + 10 + j * 3, 4, "%02X ", byte_at(start + j));
        }
    } else {
        SET(v->lines[0], "ASCII");
        int pos = 0;
        for (int i = 0; pos < d.used && i < first + ROWS; i++)
            pos = next_text(pos, i < first ? NULL : v->lines[i - first + 1]);
    }
    if (!d.used)
        SET(v->lines[3], "%s", d.connected ? "Waiting for data..." : "No data");
    if (!d.connected || d.paused) {
        SET(v->lines[9], "%s   Row %d/%d", d.connected ? "Paused: RX discarded" : "Closed",
            rows ? first + 1 : 0, rows);
        SET(v->hint, "Up/Down Scroll   A %s   B %s", d.connected ? "Resume" : "Save",
            d.connected ? "Menu" : "Back");
    } else {
        char id[20] = "";
        if (d.can && d.filter >= 0)
            SET(id, " ID %X", (unsigned)d.filter);
        SET(v->lines[9], "RX %llu  Last %d %s%s", d.total, d.used, d.can ? "frames" : "bytes", id);
        SET(v->hint, "A Pause    B Menu    < > %s%s", d.can ? "Filter" : d.hex ? "ASCII" : "Hex",
            d.can && analyzer_armed() ? "    Trigger armed" : "");
    }
}

static void confirm_view(struct view *v)
{
    if (d.screen == START_CAN) {
        SET(v->subtitle, "Start %s at %u kbit/s?", d.links[d.port].name, bitrates[d.speed] / 1000);
        SET(v->lines[0], "The interface will stay up in");
        SET(v->lines[1], "listen-only mode after disconnect.");
        SET(v->lines[5], "Start listen-only capture");
    } else {
        SET(v->lines[0], "Transmit on this serial port?");
        for (int i = 0; i <= d.cursor / 2; i++)
            snprintf(v->lines[1] + i * 3, 4, "%02X ", d.tx[i]);
        SET(v->lines[5], "Send %d byte(s)", d.cursor / 2 + 1);
    }
    SET(v->lines[4], "Cancel");
    v->selected = 4 + d.row;
    SET(v->hint, "A Select    B Cancel");
}

void debug_view(struct view *v)
{
    SET(v->title, "%s Debug", d.can ? "CAN" : "Serial");
    SET(v->subtitle, "%s", d.session);
    switch (d.screen) {
    case ANALYZER: analyzer_view(v, wb_millis()); break;
    case TERMINAL: terminal_view(v); break;
    case SETUP: setup_view(v); break;
    case LIVE: live_view(v); break;
    case START_CAN:
    case CONFIRM_TX: confirm_view(v); break;
    case MENU:
        SET(v->lines[0], "Return to monitor");
        SET(v->lines[1], "%s capture", d.paused ? "Resume" : "Pause");
        SET(v->lines[2], "%s", d.can ? "Filter by CAN ID" : d.hex ? "Show ASCII" : "Show hex");
        SET(v->lines[3], "%s", d.can ? "Clear ID filter" : "Send hex bytes");
        if (d.can) {
            SET(v->lines[4], "CAN activity and rates");
            SET(v->lines[5], "Capture trigger    %s", analyzer_armed() ? "Armed" : "Off");
        } else {
            SET(v->lines[4], "Command presets");
            SET(v->lines[5], "Decode bytes");
            SET(v->lines[6], "Timestamped RX / TX");
        }
        SET(v->lines[menu_rows()-3], "Export %s CSV", d.can ? "CAN" : "RX / TX");
        SET(v->lines[menu_rows()-2], "Save %s log", d.can ? "CAN" : "raw RX");
        SET(v->lines[menu_rows()-1], "%s", d.connected ? "Disconnect" : "Port setup");
        v->selected = d.row;
        SET(v->hint, "%s", *d.notice ? d.notice : "A Select    B Return");
        break;
    case FILTER:
    case TX:
        if (d.can) {
            SET(v->lines[0], "Exact CAN ID (hex)");
            SET(v->lines[2], "%08X", d.edit);
            SET(v->lines[3], "%*s^", d.cursor, "");
            SET(v->lines[5], "Applies to incoming frames only.");
        } else {
            SET(v->lines[0], "Enter up to eight hex bytes");
            for (int i = 0; i < COUNT(d.tx); i++)
                snprintf(v->lines[2] + i * 3, 4, "%02X ", d.tx[i]);
            SET(v->lines[3], "%*s^", d.cursor + d.cursor / 2, "");
            SET(v->lines[5], "Send through cursor: %d byte(s)", d.cursor / 2 + 1);
        }
        SET(v->lines[7], "Left/Right moves. Up/Down edits.");
        SET(v->hint, "A %s    B Cancel", d.can ? "Apply" : "Review");
        break;
    }
    if (d.notice[0] && d.screen != MENU)
        SET(v->lines[9], "%.44s", d.notice);
}
