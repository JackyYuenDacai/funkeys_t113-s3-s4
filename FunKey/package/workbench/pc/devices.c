/* In-process fixtures for the Windows simulator. No host ports.
 * Using LVGL's ticks lets the CLI self-test advance time without sleeping. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
/* winuser.h edit-control word breaks collide with Workbench keys. */
#undef WB_LEFT
#undef WB_RIGHT
#include "wb.h"
#include "wb_can.h"
#include "wb_serial.h"
#include "modbus.h"
#include "record_storage.h"
#include "terminal.h"
#include "lvgl.h"

#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdio.h>
#include <string.h>

const char *wb_request_power(bool restart)
{
    return restart ? "Demo only - restart" : "Demo only - power off";
}

static struct wb_can_link links[] = {
    { "can0", 1, 500000, true, true, true },
    { "can1", 2, 0, false, false, true }
};
static int can_fd = -1, filter;
static uint32_t can_tick, sequence;

/* Sample the same simulated motor over both ports, even when a recorder
 * opens them at different times. Supply voltage is in tenths of a volt. */
struct sample { unsigned rpm, temp, voltage; };

static struct sample motor(void)
{
    unsigned t = lv_tick_get() / 100u;
    unsigned load = t % 80u, heat = (t / 4u) % 60u;
    if (load > 40) load = 80 - load;
    if (heat > 30) heat = 60 - heat;
    return (struct sample){1100 + load * 80, 48 + heat, 126 - load / 5};
}

int wb_can_list(struct wb_can_link *out, size_t cap)
{
    if (!out || !cap) return -EINVAL;
    size_t count = cap < 2 ? cap : 2;
    memcpy(out, links, count * sizeof(*out));
    return (int)count;
}

static struct wb_can_link *find_link(const struct wb_can_link *link)
{
    if (!link || link->index < 1 || link->index > 2) return NULL;
    struct wb_can_link *selected = &links[link->index - 1];
    return !strcmp(link->name, selected->name) ? selected : NULL;
}

int wb_can_start(const struct wb_can_link *link, unsigned bitrate)
{
    struct wb_can_link *port = find_link(link);
    if (!port || !bitrate || bitrate > 1000000) return -EINVAL;
    if (port->up) return -EBUSY;
    port->up = port->listen_only = true;
    port->bitrate = bitrate;
    return 0;
}

int wb_can_open(const struct wb_can_link *link)
{
    struct wb_can_link *port = find_link(link);
    if (!port) return -EINVAL;
    if (!port->up) return -ENODEV;
    /* debug_leave owns and closes this descriptor exactly as on Linux. */
    can_fd = _open("NUL", _O_RDONLY | _O_BINARY | _O_NOINHERIT);
    if (can_fd < 0) return -errno;
    filter = -1;
    sequence = 0;
    can_tick = lv_tick_get() - 150u;
    return can_fd;
}

int wb_can_filter(int fd, int id)
{
    if (fd < 0 || fd != can_fd) return -EBADF;
    if (id < -1 || id > 0x1fffffff) return -EINVAL;
    filter = id;
    return 0;
}

int wb_can_read(int fd, struct wb_can_frame *out)
{
    static const unsigned ids[] = {0x120, 0x241, 0x120, 0x306, 0x120, 0x18FF5022};
    if (fd < 0 || fd != can_fd) return -EBADF;
    if (!out) return -EINVAL;
    if (lv_tick_elaps(can_tick) < 150u) return 0;
    can_tick = lv_tick_get();
    unsigned n = sequence++, id = ids[n % (sizeof(ids) / sizeof(ids[0]))];
    if (filter != -1 && (unsigned)filter != id) return 0;
    *out = (struct wb_can_frame){
        .id = id, .extended = id > 0x7ff, .len = 8,
        .data = {0x01, (unsigned char)(0x70 + n % 18), 0x00, (unsigned char)id,
                 0x24, 0x0c, 0x00, (unsigned char)n}
    };
    if (id == 0x120) {
        /* DBC motor frame, little-endian RPM and voltage. */
        struct sample s = motor();
        out->data[0] = s.rpm & 255u;
        out->data[1] = s.rpm >> 8;
        out->data[2] = s.temp + 40;
        out->data[3] = s.voltage & 255u;
        out->data[4] = s.voltage >> 8;
    }
    unsigned ms = n * 150u;
    snprintf(out->time, sizeof(out->time), "%02u:%02u:%02u.%03u",
             (12 + ms / 3600000) % 24, ms / 60000 % 60, ms / 1000 % 60, ms % 1000);
    snprintf(out->ident, sizeof(out->ident), out->extended ? "%08X" : "%03X", id);
    for (unsigned i = 0; i < out->len; i++)
        snprintf(out->bytes + i * 3, sizeof(out->bytes) - i * 3,
                 i == 7 ? "%02X" : "%02X ", out->data[i]);
    return 1;
}

static const struct wb_serial_port ports[] = {
    { "ttyUSB0", "Demo USB serial", true },
    { "ttyACM0", "Demo CDC ACM", true },
    { "ttyS0", "Boot console", false },
    { "ttyS1", "Bluetooth", false }
};
enum { PORT_COUNT = sizeof(ports) / sizeof(ports[0]) };
static const char *serial_error = "";
static struct {
    bool open, rtu;
    uint32_t tick;
    unsigned packet;
    unsigned char queue[256]; /* One RTU response, including up to 125 registers. */
    size_t count;
} serial;

static int fail(const char *message)
{
    serial_error = message;
    return -1;
}

const char *wb_serial_error(void) { return serial_error; }

int wb_serial_list(struct wb_serial_port *out, size_t cap)
{
    if (!cap) return 0;
    if (!out) return fail("Missing port list");
    size_t count = cap < PORT_COUNT ? cap : PORT_COUNT;
    memcpy(out, ports, count * sizeof(*out));
    return (int)count;
}

static int open_port(const char *name, unsigned baud, bool rtu)
{
    if (serial.open) return fail("Already connected");
    int i = 0;
    while (i < PORT_COUNT && (!name || strcmp(name, ports[i].name))) i++;
    if (i == PORT_COUNT || !ports[i].available) return fail("Reserved or missing port");
    if (!baud) return fail("Invalid baud");
    memset(&serial, 0, sizeof(serial));
    serial.open = true;
    serial.rtu = rtu;
    serial.tick = lv_tick_get() - 600u;
    serial_error = "";
    return 0;
}

int wb_serial_open(const char *name, unsigned baud)
{
    return open_port(name, baud, false);
}

int wb_serial_open_config(const char *name, unsigned baud, char parity, unsigned stop_bits)
{
    if ((parity != 'N' && parity != 'E' && parity != 'O') ||
        (stop_bits != 1 && stop_bits != 2)) return fail("Invalid serial format");
    return open_port(name, baud, true);
}

void wb_serial_close(void) { serial.open = false; }

/* Each simulated slave has two independent banks of varying register values.
 * Ignore broadcasts and damaged frames. Return RTU exceptions for bad queries. */
static void reply_rtu(const uint8_t *req)
{
    if (!req[0] || req[0] > 247 ||
        modbus_crc(req, 6) != (uint16_t)(req[6] | req[7] << 8)) return;
    unsigned start = (req[2] << 8) | req[3];
    unsigned count = (req[4] << 8) | req[5];
    uint8_t *out = serial.queue;
    out[0] = req[0];
    out[1] = req[1];
    size_t n = 3;
    if (req[1] != 3 && req[1] != 4) out[2] = 1;
    else if (!count || count > 125) out[2] = 3;
    else if (start + count > 65536u) out[2] = 2;
    else {
        out[2] = (uint8_t)(count * 2);
        unsigned base = req[0] * 100u + (req[1] == 4 ? 1000u : 0u) + serial.packet++ % 100u;
        for (unsigned i = 0; i < count; i++) {
            uint16_t value = (uint16_t)(base + start + i);
            out[n++] = value >> 8;
            out[n++] = value & 255u;
        }
    }
    if (n == 3) out[1] |= 0x80;
    uint16_t crc = modbus_crc(out, n);
    out[n++] = crc & 255u;
    out[n++] = crc >> 8;
    serial.count = n;
    serial.tick = lv_tick_get();
}

int wb_serial_write(const void *buf, size_t size)
{
    if (!serial.open) return fail("Not connected");
    if (!size) return 0;
    if (!buf || size > 8) return fail("Send up to eight bytes");
    if (serial.rtu) {
        if (serial.count) return 0;
        if (size == 8) reply_rtu(buf);
        return (int)size;
    }
    if (size > sizeof(serial.queue) - serial.count) return 0;
    memcpy(serial.queue + serial.count, buf, size);
    serial.count += size;
    return (int)size;
}

int wb_serial_read(void *buf, size_t size)
{
    if (!serial.open) return fail("Not connected");
    if (!size) return 0;
    if (!buf) return fail("Missing RX buffer");
    if (serial.rtu) {
        if (!serial.count || lv_tick_elaps(serial.tick) < 20u) return 0;
    } else if (!serial.count && lv_tick_elaps(serial.tick) >= 600u) {
        serial.tick = lv_tick_get();
        struct sample s = motor();
        serial.count = (size_t)snprintf((char *)serial.queue, sizeof(serial.queue),
            "%u,%u,%u.%u\r\n", s.rpm, s.temp, s.voltage / 10, s.voltage % 10);
    }
    if (size > serial.count) size = serial.count;
    memcpy(buf, serial.queue, size);
    serial.count -= size;
    memmove(serial.queue, serial.queue + size, serial.count);
    return (int)size;
}

/* Keep only the eight newest captures. Match the monitor's bounded ring. */
enum { LOGS = 8 };
static struct capture {
    char name[WB_COLS];
    bool binary;
    size_t size;
    unsigned char bytes[TERMINAL_EXPORT_CAP];
} logs[LOGS];
static unsigned saved;

int wb_save_log(const char *prefix, const char *data, size_t len)
{
    if (!prefix || !data || !len) return -EINVAL;
    bool binary = !strcmp(prefix, "serial");
    const char *suffix = binary ? "serial.bin" : !strcmp(prefix, "can") ? "can.txt" :
        !strcmp(prefix, "can-csv") ? "can.csv" : !strcmp(prefix, "serial-csv") ? "serial.csv" : NULL;
    if (!suffix) return -EINVAL;
    if (len > (binary ? WB_SERIAL_BYTES : sizeof(logs[0].bytes))) return -EFBIG;
    struct capture *c = &logs[saved % LOGS];
    snprintf(c->name, sizeof(c->name), "demo-%04u-%s", ++saved, suffix);
    c->binary = binary;
    c->size = len;
    memcpy(c->bytes, data, len);
    return 0;
}

/* The monitor's short snapshots stay in memory. Recorder segments persist
 * on the mock SD card. Keep the newest segment names within the row limit. */
static int disk_logs(char lines[][WB_COLS], int cap)
{
    int rc = record_storage_check_dir();
    if (rc) return rc == -ENOENT ? 0 : rc;
    WIN32_FIND_DATAA file;
    HANDLE search = FindFirstFileA(RECORD_LOGS "/*.csv", &file);
    if (search == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : -EIO;
    int n = 0;
    do {
        const char *name = file.cFileName;
        if ((file.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) ||
            !record_storage_valid_name(name) || (n == cap && strcmp(name, lines[n-1]) <= 0))
            continue;
        int i = n < cap ? n++ : n - 1;
        while (i && strcmp(name, lines[i-1]) > 0) {
            strcpy(lines[i], lines[i-1]);
            --i;
        }
        strcpy(lines[i], name);
    } while (FindNextFileA(search, &file));
    if (GetLastError() != ERROR_NO_MORE_FILES) n = -EIO;
    FindClose(search);
    return n;
}

int wb_logs(char lines[][WB_COLS], int cap)
{
    int n = 0;
    while (n < cap && n < LOGS && (unsigned)n < saved) {
        strcpy(lines[n], logs[(saved - 1 - n) % LOGS].name);
        n++;
    }
    if (n >= cap) return n;
    int extra = disk_logs(lines + n, cap - n);
    if (extra < 0) return n ? n : extra;
    return n + extra;
}

/* Only read the bounded prefix needed for the preview. The mock SD card
 * can be edited externally, so reject links and sanitize non-text bytes. */
static int disk_preview(const char *name, struct capture *preview)
{
    if (!record_storage_valid_name(name)) return -ENOENT;
    int rc = record_storage_check_dir();
    if (rc) return rc;
    char path[sizeof(RECORD_LOGS) + WB_COLS];
    snprintf(path, sizeof(path), "%s/%s", RECORD_LOGS, name);
    HANDLE file = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                              NULL, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (file == INVALID_HANDLE_VALUE) return -ENOENT;
    BY_HANDLE_FILE_INFORMATION info;
    DWORD n;
    if (!GetFileInformationByHandle(file, &info) ||
        (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
        rc = -EINVAL;
    else if (!ReadFile(file, preview->bytes, sizeof(preview->bytes), &n, NULL)) rc = -EIO;
    CloseHandle(file);
    if (rc) return rc;
    preview->binary = false;
    preview->size = 0;
    for (DWORD i = 0; i < n; i++) {
        unsigned char ch = preview->bytes[i];
        if (ch == '\r') continue;
        preview->bytes[preview->size++] = ch == '\n' || (ch >= 32 && ch <= 126) ? ch : '.';
    }
    return 0;
}

int wb_read_log(const char *name, char lines[][WB_COLS], int cap)
{
    if (!name || !lines) return -EINVAL;
    const struct capture *c = NULL;
    for (int i = 0; i < LOGS; i++)
        if (logs[i].size && !strcmp(name, logs[i].name)) c = &logs[i];
    struct capture preview;
    if (!c) {
        int rc = disk_preview(name, &preview);
        if (rc) return rc;
        c = &preview;
    }
    int count = 0;
    size_t pos = 0;
    while (count < cap && pos < c->size) {
        char *row = lines[count++];
        if (c->binary) {
            int n = snprintf(row, WB_COLS, "%06X ", (unsigned)pos);
            for (int i = 0; i < WB_BYTES_PER_ROW && pos < c->size; i++)
                n += snprintf(row + n, WB_COLS - n, " %02X", c->bytes[pos++]);
        } else {
            size_t start = pos;
            while (pos < c->size && c->bytes[pos] != '\n') pos++;
            bool csv = strstr(name, ".csv") != NULL;
            if (!csv && pos - start > 44 && c->bytes[start + 2] == ':') start += 3;
            while (csv && pos - start > 44 && count < cap) {
                memcpy(row, c->bytes + start, 44);
                row[44] = 0;
                row = lines[count++];
                start += 44;
            }
            size_t n = pos - start > 44 ? 44 : pos - start;
            memcpy(row, c->bytes + start, n);
            row[n] = 0;
            if (pos < c->size) pos++;
        }
    }
    return count;
}

int controller_battery(void) { return -1; }

int wb_inspect(enum page page, char lines[][WB_COLS], int cap)
{
    static const char *const i2c[] = {
        "Demo: registered I2C devices", "Bus 0   sunxi-twi",
        "0 0x67  pmhid [pmhid]", "Bus 2   sunxi-twi", "2 0x28  sw42000 [touch]", NULL
    };
    static const char *const gpio[] = {
        "Demo: GPIO ownership", "gpiochip0   sunxi-pinctrl",
        " 39 PB7       in  AL touch-irq", "118 PD22      out AL touch-reset", NULL
    };
    static const char *const display[] = {
        "Demo: G1392 display handoff", "boot_disp  0x00000104",
        "U-Boot  1080x1240  16 bpp", "Linux   1080x1240  16 bpp",
        "Stride 2160 B  offset 0,0", "DISP2: copied boot_fb0", NULL
    };
    static const char *const system[] = {
        "T113Boy PC simulator", "Demo target   T113 Cortex-A7",
        "Display       1080x1240 RGB565", "CAN and UART  Simulated",
        "Log storage   Session only", NULL
    };
    const char *const *rows;
    switch (page) {
    case PAGE_I2C: rows = i2c; break;
    case PAGE_GPIO: rows = gpio; break;
    case PAGE_DISPLAY: rows = display; break;
    case PAGE_SYSTEM: rows = system; break;
    default: return 0;
    }
    int n = 0;
    while (n < cap && rows[n]) {
        snprintf(lines[n], WB_COLS, "%s", rows[n]);
        n++;
    }
    return n;
}
