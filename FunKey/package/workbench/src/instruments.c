/* CAN dashboard and signal plotter. Keep the sample path independent of
 * LVGL. The renderer receives a bounded snapshot in chronological order. */
#include "instruments.h"
#include "dbc.h"
#include "wb_serial.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SET(dst, ...) snprintf((dst), sizeof(dst), __VA_ARGS__)
#define COUNT(a) ((int)(sizeof(a)/sizeof((a)[0])))

enum screen { SETUP, FILES_LIST, SIGNALS_LIST, LIVE };
enum setting { OPEN, SOURCE, PORT, FORMAT, CHANNEL, RESCAN, SETTINGS };
enum { PORTS = 16, COLUMNS = 32, STALE_MS = 3000 };
static const unsigned bauds[] = {9600, 19200, 38400, 57600, 115200, 230400};

static struct {
    enum screen screen;
    bool plotter, serial, connected, paused;
    int row, cursor, file, files, channels, channel;
    char names[DBC_FILES][DBC_NAME], notice[WB_COLS];
    int port, ports, speed, fd;
    struct wb_can_link links[PORTS];
    struct wb_serial_port ports_info[PORTS];

    /* Keep partial rows across read calls, including split CRLF pairs. */
    char line[512];
    size_t used;
    bool discard, malformed, stale;
    float data[CHART_SAMPLES];
    unsigned next, count, received;
    uint32_t last;
} s;

static int cycle(int position, int step, int n)
{
    return n ? (position + step + n) % n : 0;
}

static void select_file(int i)
{
    s.file = i;
    s.channel = 0;
    s.channels = dbc_load(s.names[i]);
    if (s.channels <= 0) {
        s.channels = 0;
        SET(s.notice, "%.42s", dbc_error());
    }
}

static void scan(void)
{
    s.notice[0] = 0;
    s.channel = s.port = 0;
    if (s.serial) {
        s.channels = COLUMNS;
        s.ports = wb_serial_list(s.ports_info, PORTS);
    } else {
        s.channels = s.file = 0;
        s.files = dbc_list(s.names, DBC_FILES);
        if (s.files > 0) select_file(0);
        else if (s.files < 0) {
            s.files = 0;
            SET(s.notice, "%.42s", dbc_error());
        }
        s.ports = wb_can_list(s.links, PORTS);
    }
    if (s.ports < 0) {
        SET(s.notice, "%.42s", s.serial ? wb_serial_error() : strerror(-s.ports));
        s.ports = 0;
    }
    for (int i = 0; i < s.ports; ++i) {
        if (s.serial ? s.ports_info[i].available : s.links[i].up) {
            s.port = i;
            break;
        }
    }
}

void instruments_leave(void)
{
    if (s.connected) {
        if (s.serial) wb_serial_close();
        else close(s.fd);
        s.connected = false;
    }
    s.screen = SETUP;
}

void instruments_enter(bool plotter)
{
    instruments_leave();
    memset(&s, 0, sizeof s);
    s.plotter = s.serial = plotter;
    s.speed = 4;
    scan();
}

bool instruments_busy(void)
{
    return s.connected && !s.paused;
}

static void clear_samples(void)
{
    s.count = s.next = 0;
    s.malformed = s.stale = false;
    if (s.used) s.discard = true;
    s.used = 0;
}

static bool filter(int channel)
{
    const struct dbc_signal *signal = dbc_get(channel);
    int rc = wb_can_filter(s.fd, (int)signal->id);
    if (rc < 0) SET(s.notice, "Filter: %.32s", strerror(-rc));
    return rc == 0;
}

static void start(void)
{
    if (!s.ports) {
        SET(s.notice, "No port. Connect a device and rescan.");
        return;
    }
    if (s.serial) {
        const struct wb_serial_port *p = &s.ports_info[s.port];
        if (!p->available) {
            SET(s.notice, "%.40s", p->status);
            return;
        }
        if (wb_serial_open(p->name, bauds[s.speed]) < 0) {
            SET(s.notice, "%.42s", wb_serial_error());
            return;
        }
    } else {
        if (!s.channels) {
            SET(s.notice, "Select a DBC with supported signals.");
            return;
        }
        if (!s.links[s.port].up) {
            SET(s.notice, "Start link in CAN Debug, then rescan.");
            return;
        }
        s.fd = wb_can_open(&s.links[s.port]);
        if (s.fd < 0) {
            SET(s.notice, "Open: %.34s", strerror(-s.fd));
            return;
        }
        if (!filter(s.channel)) {
            close(s.fd);
            return;
        }
    }
    s.paused = false;
    s.connected = true;
    s.screen = LIVE;
    clear_samples();
    s.discard = false;
}

/* Keep the graph's span arithmetic within float range even for malformed
 * input and outliers. The DBC decoder performs the scaling in double. */
static bool representable(double value)
{
    return value >= -1e30 && value <= 1e30;
}

static void push(double value, uint32_t now)
{
    if (!representable(value)) {
        s.malformed = true;
        return;
    }
    s.data[s.next] = (float)value;
    ++s.received;
    s.next = (s.next + 1) % CHART_SAMPLES;
    if (s.count < CHART_SAMPLES) ++s.count;
    s.last = now;
    s.stale = false;
}

static void parse_line(uint32_t now)
{
    char *field = s.line;
    for (int i = 0; i < s.channel; ++i) {
        field = strchr(field, ',');
        if (!field) { s.malformed = true; return; }
        ++field;
    }
    field[strcspn(field, ",")] = 0;
    field += strspn(field, " \t");
    char *end;
    errno = 0;
    double value = strtod(field, &end);
    if (end == field || errno == ERANGE || strspn(field, "+-.0123456789eE") != (size_t)(end-field) ||
        end[strspn(end, " \t")]) {
        s.malformed = true;
        return;
    }
    push(value, now);
}

static void receive(const char *bytes, int n, uint32_t now)
{
    for (int i = 0; i < n; ++i) {
        char c = bytes[i];
        if (c == '\n' || c == '\r') {
            if (!s.discard && s.used && !s.paused) {
                s.line[s.used] = 0;
                parse_line(now);
            }
            s.used = 0;
            s.discard = false;
        } else if (s.paused) {
            s.discard = true;
        } else if (!s.discard) {
            if (!c || s.used >= sizeof s.line - 1) s.discard = s.malformed = true;
            else s.line[s.used++] = c;
        }
    }
}

bool instruments_tick(uint32_t now)
{
    if (!s.connected) return false;
    /* More than one burst can arrive in the same millisecond, even after
     * the ring is full. Count accepted samples rather than comparing time. */
    unsigned before = s.received;
    bool malformed = s.malformed, stale = s.stale;
    /* Bound work per pass. Drain the queue even when the graph is frozen. */
    for (int i = 0; i < (s.serial ? 4 : 256); ++i) {
        int rc;
        if (s.serial) {
            char bytes[512];
            rc = wb_serial_read(bytes, sizeof bytes);
            if (rc > 0) receive(bytes, rc, now);
        } else {
            struct wb_can_frame frame;
            rc = wb_can_read(s.fd, &frame);
            double value;
            if (rc > 0 && !s.paused && dbc_decode(dbc_get(s.channel), &frame, &value))
                push(value, now);
        }
        if (rc < 0) {
            SET(s.notice, "RX: %.36s", s.serial ? wb_serial_error() : strerror(-rc));
            instruments_leave();
            return true;
        }
        if (!rc) break;
    }
    if (!s.paused && s.count && now - s.last >= STALE_MS) s.stale = true;
    return s.received != before || s.malformed != malformed || s.stale != stale;
}

static void select_channel(int channel)
{
    if (s.channel == channel) return;
    if (!s.serial && s.connected && !filter(channel)) {
        instruments_leave();
        return;
    }
    s.channel = channel;
    clear_samples();
}

static void setting_key(enum key key)
{
    int d = key == WB_LEFT || key == WB_UP ? -1 : 1;
    if (key == WB_UP || key == WB_DOWN) {
        s.row = cycle(s.row, d, SETTINGS);
        if (s.row == SOURCE && !s.plotter) s.row += d;
        return;
    }
    s.notice[0] = 0;
    switch (s.row) {
    case OPEN:
        if (key == WB_A) start();
        break;
    case SOURCE:
        if (s.plotter) { s.serial = !s.serial; scan(); }
        break;
    case PORT:
        s.port = cycle(s.port, d, s.ports);
        break;
    case FORMAT:
        if (s.serial) s.speed = cycle(s.speed, d, COUNT(bauds));
        else if (!s.files) scan();
        else if (key == WB_A) { s.screen = FILES_LIST; s.cursor = s.file; }
        else select_file(cycle(s.file, d, s.files));
        break;
    case CHANNEL:
        if (!s.channels) SET(s.notice, "Load a DBC first.");
        else if (key == WB_A) { s.screen = SIGNALS_LIST; s.cursor = s.channel; }
        else select_channel(cycle(s.channel, d, s.channels));
        break;
    case RESCAN:
        if (key == WB_A) scan();
        break;
    }
}

static int choices(void)
{
    return s.screen == FILES_LIST ? s.files : s.channels;
}

static void picker_key(enum key key)
{
    if (key == WB_A) {
        if (s.screen == FILES_LIST) select_file(s.cursor);
        else select_channel(s.cursor);
        s.screen = SETUP;
    } else if (key == WB_UP || key == WB_DOWN) {
        s.cursor = cycle(s.cursor, key == WB_UP ? -1 : 1, choices());
    } else if (key == WB_LEFT || key == WB_RIGHT) {
        int n = s.cursor + (key == WB_LEFT ? -WB_ROWS : WB_ROWS);
        s.cursor = n < 0 ? 0 : n >= choices() ? choices() - 1 : n;
    }
}

bool instruments_key(enum key key)
{
    if (key == WB_B) {
        if (s.screen == SETUP) return true;
        instruments_leave();
        return false;
    }
    if (s.screen == LIVE) {
        if (key == WB_A) {
            s.paused = !s.paused;
            if (s.used) s.discard = true;
            s.used = 0;
        } else if (key == WB_START) clear_samples();
        else if (!s.paused && (key == WB_LEFT || key == WB_RIGHT))
            select_channel(cycle(s.channel, key == WB_LEFT ? -1 : 1, s.channels));
    } else if (key != WB_START) {
        if (s.screen == SETUP) setting_key(key);
        else picker_key(key);
    }
    return false;
}

bool instruments_tap(int row)
{
    if (row < 0 || row >= WB_ROWS) return false;
    if (s.screen == LIVE) {
        if (row == 8) return instruments_key(WB_RIGHT);
    } else if (s.screen == SETUP) {
        if (row >= SETTINGS || (row == SOURCE && !s.plotter)) return false;
        s.row = row;
    } else {
        int index = s.cursor / WB_ROWS * WB_ROWS + row;
        if (index >= choices()) return false;
        s.cursor = index;
    }
    return instruments_key(WB_A);
}

static void picker_view(struct view *v)
{
    int first = s.cursor / WB_ROWS * WB_ROWS;
    v->selected = s.cursor - first;
    SET(v->title, "%s", s.screen == FILES_LIST ? "Import DBC" : s.serial ? "CSV column" : "CAN signal");
    SET(v->subtitle, "%d of %d", s.cursor + 1, choices());
    for (int i = 0; i < WB_ROWS && first+i < choices(); ++i) {
        int n = first + i;
        if (s.screen == FILES_LIST) SET(v->lines[i], "%.43s", s.names[n]);
        else if (s.serial) SET(v->lines[i], "Column %d", n + 1);
        else {
            const struct dbc_signal *c = dbc_get(n);
            SET(v->lines[i], "%08X%c  %.31s", c->id, c->extended ? 'X' : ' ', c->name);
        }
    }
    SET(v->hint, "Left/right Page    A Choose    B Cancel");
}

static void setup_view(struct view *v)
{
    v->selected = s.row;
    SET(v->subtitle, "%s", s.serial ? "Line-delimited numbers or CSV" : "Classic CAN  /  Passive monitor");
    SET(v->lines[OPEN], "%s", s.plotter ? "Start plot" : "Start dashboard");
    SET(v->lines[SOURCE], "Source     %s", s.serial ? "Serial" : "CAN / DBC");
    SET(v->lines[RESCAN], "%s", s.serial ? "Rescan ports" : "Rescan ports and DBC files");
    if (s.serial) {
        const struct wb_serial_port *p = &s.ports_info[s.port];
        SET(v->lines[PORT], "Port       %.31s", s.ports ? p->name : "No ports");
        SET(v->lines[FORMAT], "Baud       %u  8N1", bauds[s.speed]);
        SET(v->lines[CHANNEL], "Field      Column %d", s.channel + 1);
        SET(v->lines[7], "%.42s", s.ports ? p->status : "Connect a USB serial adapter");
        SET(v->lines[8], "Column 1 for a single number per line");
    } else {
        const struct wb_can_link *link = &s.links[s.port];
        SET(v->lines[PORT], "Link       %s", s.ports ? link->name : "No interfaces");
        SET(v->lines[FORMAT], "DBC file   %.31s", s.files ? s.names[s.file] : "None");
        SET(v->lines[CHANNEL], "Signal     %.31s", s.channels ? dbc_get(s.channel)->name : "None");
        if (s.ports && !link->up) SET(v->lines[7], "Link down. Start it in CAN Debug.");
        else if (!s.files) SET(v->lines[7], "Copy .dbc files here, then rescan");
        else if (s.channels) {
            const struct dbc_signal *c = dbc_get(s.channel);
            SET(v->lines[7], "%s %X   %.20s", c->extended ? "Extended" : "Standard", c->id, c->unit);
        }
        SET(v->lines[8], "/mnt/FunKey/workbench/dbc");
    }
    SET(v->lines[9], "%s", s.notice);
    SET(v->hint, "Left/right Change    A Select    B Back");
}

static void live_view(struct view *v)
{
    struct chart_data *c = &v->chart;
    c->visible = true;
    c->is_gauge = !s.plotter;
    c->paused = s.paused;
    c->count = s.count;
    unsigned first = (s.next + CHART_SAMPLES - s.count) % CHART_SAMPLES;
    for (unsigned i = 0; i < s.count; ++i)
        c->samples[i] = s.data[(first + i) % CHART_SAMPLES];
    if (s.serial) {
        SET(c->name, "Column %d", s.channel + 1);
        SET(v->subtitle, "%s   %u 8N1", s.ports_info[s.port].name, bauds[s.speed]);
    } else {
        const struct dbc_signal *channel = dbc_get(s.channel);
        SET(c->name, "%.47s", channel->name);
        SET(c->unit, "%s", channel->unit);
        if (representable(channel->min) && representable(channel->max)) {
            c->gauge_min = (float)channel->min;
            c->gauge_max = (float)channel->max;
        }
        SET(v->subtitle, "%s   %s 0x%X", s.links[s.port].name,
            channel->extended ? "Extended" : "Standard", channel->id);
    }
    v->selected = -1;
    SET(v->lines[8], "%s %d / %d   %s", s.serial ? "Column" : "Signal", s.channel + 1, s.channels,
        s.paused ? "Paused" : "Left/right to switch");
    const char *status = s.paused ? "Paused" : s.stale ? "No data for 3s+" : s.count ? "Live" :
                         s.malformed ? "Invalid or missing field" : "Waiting for data";
    SET(v->lines[9], "%s   /   A %s", status, s.paused ? "Resume" : "Pause");
    SET(v->hint, "Start Clear    B Setup");
}

void instruments_view(struct view *v)
{
    if (s.screen == FILES_LIST || s.screen == SIGNALS_LIST) picker_view(v);
    else {
        SET(v->title, "%s", s.plotter ? "Signal plotter" : "CAN dashboard");
        if (s.screen == LIVE) live_view(v);
        else setup_view(v);
    }
}
