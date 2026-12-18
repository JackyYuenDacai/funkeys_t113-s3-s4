/* A separate, bounded, bidirectional trace. The original raw RX buffer
 * remains available even when the user opens an inspector or a preset. */
#include "terminal.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define SET(dest, ...) snprintf(dest, sizeof(dest), __VA_ARGS__)
#define LINE(i, ...) SET(v->lines[i], __VA_ARGS__)
#define PRESET_FILE "serial-presets-v1"
enum { BLOCKS = 512, WIDTH = 8, ROWS = 8, SLOTS = 4, BUILTINS = 4 };

struct block {
    uint32_t ms;
    bool tx;
    uint8_t len, bytes[WIDTH];
};
struct command { uint8_t len, bytes[WIDTH]; };
static const struct command builtins[BUILTINS] = {
    { 2, "\r\n" }, { 4, "AT\r\n" }, { 5, "ATI\r\n" }, { 6, "PING\r\n" }
};
static const char *const labels[BUILTINS] = {"CR + LF", "AT", "ATI", "PING"};
static struct command slots[SLOTS];
_Static_assert(sizeof(slots) == 36, "fixed-width preset file");

static struct {
    struct block ring[BLOCKS];
    int head, count;
    bool wrapped;
    enum terminal_page page;
    /* A snapshot keeps the selected bytes stable while capture continues. */
    union {
        struct block rows[BLOCKS];
        uint8_t bytes[BLOCKS * WIDTH];
    } snapshot;
    int size, pos, row, cursor;
    bool frozen, tx, big, editing, read_error;
    struct command draft;
    char message[WB_COLS];
} t;

void terminal_reset(void)
{
    memset(&t, 0, sizeof(t));
}

void terminal_log(bool tx, const void *bytes, size_t len, uint32_t now_ms)
{
    const unsigned char *p = bytes;
    while (len) {
        size_t n = len < WIDTH ? len : WIDTH;
        struct block *b = &t.ring[t.head];
        b->ms = now_ms;
        b->tx = tx;
        b->len = (uint8_t)n;
        memcpy(b->bytes, p, n);
        p += n;
        len -= n;
        t.head = (t.head + 1) % BLOCKS;
        if (t.count < BLOCKS) ++t.count;
        else t.wrapped = true;
    }
}

static const struct block *entry(int i)
{
    return &t.ring[(t.head + BLOCKS - t.count + i) % BLOCKS];
}

static void hex(char out[3 * WIDTH], const uint8_t *p, int n, bool spaces)
{
    static const char digits[] = "0123456789ABCDEF";
    for (int i = 0; i < n; i++) {
        if (i && spaces) *out++ = ' ';
        *out++ = digits[p[i] >> 4];
        *out++ = digits[p[i] & 15];
    }
    *out = 0;
}

static char printable(uint8_t c)
{
    return c >= 32 && c <= 126 ? (char)c : '.';
}

size_t terminal_export(char *dst, size_t cap)
{
    static const char header[] = "elapsed_ms,dir,hex,text\n";
    /* Worst case includes ten timestamp digits and eight doubled quotes. */
    _Static_assert(sizeof(header) + BLOCKS * 58 <= TERMINAL_EXPORT_CAP, "CSV must fit");
    if (!dst || !cap) return 0;
    dst[0] = 0;
    if (!t.count || cap < sizeof(header)) return 0;
    memcpy(dst, header, sizeof(header));
    size_t used = sizeof(header) - 1;
    for (int i = 0; i < t.count; i++) {
        const struct block *b = entry(i);
        char data[3 * WIDTH], text[2 * WIDTH + 1];
        hex(data, b->bytes, b->len, true);
        int k = 0;
        for (int j = 0; j < b->len; j++) {
            char c = printable(b->bytes[j]);
            if (c == '"') text[k++] = '"';
            text[k++] = c;
        }
        text[k] = 0;
        /* Keep arbitrary serial text from becoming a spreadsheet formula. */
        int n = snprintf(dst + used, cap - used, "%lu,%s,%s,\"|%s\"\n",
                         (unsigned long)b->ms, b->tx ? "TX" : "RX", data, text);
        if (n < 0 || (size_t)n >= cap - used) { dst[0] = 0; return 0; }
        used += (size_t)n;
    }
    return used;
}

static void load_slots(void)
{
#ifndef WB_PC
    int rc = wb_settings_read(PRESET_FILE, slots, sizeof(slots));
    if (!rc) {
        for (int i = 0; i < SLOTS; i++) if (slots[i].len > WIDTH) rc = -EINVAL;
    }
    t.read_error = rc && rc != -ENOENT;
    if (rc) memset(slots, 0, sizeof(slots));
    if (t.read_error) SET(t.message, "Cannot read slots. Check SD storage.");
#endif
}

static void save_slot(void)
{
    struct command next[SLOTS];
    memcpy(next, slots, sizeof(next));
    t.draft.len = (uint8_t)(t.cursor / 2 + 1);
    memset(t.draft.bytes + t.draft.len, 0, WIDTH - t.draft.len);
    next[t.row - BUILTINS] = t.draft;
#ifdef WB_PC
    SET(t.message, "Saved in simulator memory");
#else
    if (wb_settings_write(PRESET_FILE, next, sizeof(next))) {
        SET(t.message, "Cannot save slot. Retry or B to cancel.");
        return;
    }
    SET(t.message, "Preset saved on SD");
#endif
    memcpy(slots, next, sizeof(slots));
    t.editing = false;
}

static int preset_key(enum key key, unsigned char tx[WIDTH])
{
    if (t.editing) {
        int step = key == WB_LEFT || key == WB_DOWN ? -1 : 1;
        if (key == WB_B) t.editing = false;
        else if (key == WB_A) save_slot();
        else if (key == WB_LEFT || key == WB_RIGHT)
            t.cursor = (t.cursor + 2 * WIDTH + step) % (2 * WIDTH);
        else if (key == WB_UP || key == WB_DOWN) {
            int shift = (t.cursor & 1) ? 0 : 4;
            uint8_t *p = &t.draft.bytes[t.cursor / 2];
            int nibble = ((*p >> shift) + 16 + step) % 16;
            *p = (uint8_t)((*p & ~(15 << shift)) | (nibble << shift));
        }
        return 0;
    }
    if (key == WB_B) return -1;
    if (key == WB_UP || key == WB_DOWN) {
        t.row = (t.row + BUILTINS + SLOTS + (key == WB_UP ? -1 : 1)) % (BUILTINS + SLOTS);
        return 0;
    }
    bool custom = t.row >= BUILTINS;
    const struct command *cmd = custom ? &slots[t.row - BUILTINS] : &builtins[t.row];
    if (custom && (key == WB_LEFT || key == WB_RIGHT || (key == WB_A && !cmd->len))) {
        if (t.read_error) return 0;
        t.editing = true;
        t.draft = *cmd;
        t.cursor = cmd->len ? 2 * cmd->len - 1 : 0;
    } else if (key == WB_A && cmd->len) {
        memset(tx, 0, WIDTH);
        memcpy(tx, cmd->bytes, cmd->len);
        return cmd->len;
    }
    return 0;
}

static void preset_view(struct view *v)
{
    SET(v->title, "Serial presets");
    if (t.editing) {
        char data[3 * WIDTH];
        hex(data, t.draft.bytes, WIDTH, true);
        SET(v->subtitle, "Edit slot %d    /    Hexadecimal", t.row - BUILTINS + 1);
        LINE(0, "Left/right move. Up/down edit.");
        LINE(2, "%s", data);
        v->highlight[2] = UINT64_C(1) << (t.cursor + t.cursor / 2);
        LINE(3, "%*s^", t.cursor + t.cursor / 2, "");
        LINE(5, "Save through cursor    %d byte(s)", t.cursor / 2 + 1);
        LINE(6, "Cancel");
        SET(v->hint, "A Save preset    B Discard");
    } else {
        SET(v->subtitle, "All commands require a separate Send confirmation");
        for (int i = 0; i < BUILTINS + SLOTS; i++) {
            char data[3 * WIDTH];
            bool custom = i >= BUILTINS;
            const struct command *c = custom ? &slots[i - BUILTINS] : &builtins[i];
            hex(data, c->bytes, c->len, true);
            if (custom) LINE(i, "Slot %d     %s", i - BUILTINS + 1, t.read_error ? "Unavailable" :
                             c->len ? data : "Empty");
            else LINE(i, "%-11s%s", labels[i], data);
        }
        if (t.row >= BUILTINS && !t.read_error) LINE(8, "Edit slot %d", t.row - BUILTINS + 1);
        v->selected = t.row;
        SET(v->hint, "A Review    Left/right Edit slot    B Back");
    }
    LINE(9, "%s", t.message);
}

static void snapshot_bytes(void)
{
    t.size = t.pos = 0;
    for (int i = 0; i < t.count; i++) {
        const struct block *b = entry(i);
        if (b->tx != t.tx) continue;
        memcpy(t.snapshot.bytes + t.size, b->bytes, b->len);
        t.size += b->len;
    }
}

static void freeze_log(void)
{
    t.frozen = true;
    t.size = t.count;
    t.pos = t.count > ROWS ? t.count - ROWS : 0;
    for (int i = 0; i < t.count; i++) t.snapshot.rows[i] = *entry(i);
}

void terminal_open(enum terminal_page page)
{
    t.page = page;
    t.row = t.pos = 0;
    t.frozen = t.editing = t.tx = false;
    t.message[0] = 0;
    if (page == TERMINAL_DECODE) snapshot_bytes();
    if (page == TERMINAL_PRESETS) load_slots();
}

int terminal_key(enum key key, unsigned char tx[WIDTH])
{
    if (!t.read_error) t.message[0] = 0;
    if (t.page == TERMINAL_PRESETS) return preset_key(key, tx);
    if (key == WB_B) return -1;

    bool horizontal = key == WB_LEFT || key == WB_RIGHT;
    int step = key == WB_UP || key == WB_LEFT ? -1 : 1;
    int limit;
    if (t.page == TERMINAL_DECODE) {
        if (key == WB_A) { t.big = !t.big; return 0; }
        if (key == WB_START) { t.tx = !t.tx; snapshot_bytes(); return 0; }
        t.pos += horizontal ? step : WIDTH * step;
        limit = t.size - 1;
    } else {
        if (key == WB_A || key == WB_START) {
            if (t.frozen) t.frozen = false;
            else freeze_log();
            return 0;
        }
        if (!t.frozen) freeze_log();
        t.pos += horizontal ? ROWS * step : step;
        limit = t.size - ROWS;
    }
    if (t.pos > limit) t.pos = limit;
    if (t.pos < 0) t.pos = 0;
    return 0;
}

int terminal_tap(int row, unsigned char tx[WIDTH])
{
    if (row < 0 || row >= WB_ROWS) return 0;
    if (t.page == TERMINAL_PRESETS) {
        if (t.editing) {
            if (row == 5 || row == 6) return terminal_key(row == 5 ? WB_A : WB_B, tx);
        } else if (row < SLOTS + BUILTINS) {
            t.row = row;
            return terminal_key(WB_A, tx);
        } else if (row == 8) return terminal_key(WB_RIGHT, tx);
    } else if (t.page == TERMINAL_DECODE) {
        if (row == 4) return terminal_key(WB_A, tx);
        if (row == 8) return terminal_key(WB_START, tx);
        if (row == 9) snapshot_bytes();
    } else if (row == 9) return terminal_key(WB_A, tx);
    return 0;
}

static void decode_view(struct view *v)
{
    SET(v->title, "Byte inspector");
    SET(v->subtitle, "%s snapshot    /    %d bytes", t.tx ? "TX" : "RX", t.size);
    SET(v->hint, "Arrows Move    A Endian    Start RX/TX    B Back");
    LINE(4, "Byte order     < %s >", t.big ? "Big-endian" : "Little-endian");
    LINE(8, "Switch to %s", t.tx ? "RX" : "TX");
    LINE(9, "Refresh snapshot");
    if (!t.size) {
        LINE(0, "No bytes in this direction");
        return;
    }

    int start = t.pos / WIDTH * WIDTH;
    char data[3 * WIDTH], bits[9];
    hex(data, t.snapshot.bytes + start, t.size - start < WIDTH ? t.size - start : WIDTH, true);
    LINE(0, "%04X    %s", start, data);
    v->highlight[0] = UINT64_C(3) << (8 + 3 * (t.pos - start));
    LINE(1, "%*s^", 8 + 3 * (t.pos - start), "");
    uint8_t b = t.snapshot.bytes[t.pos];
    for (int i = 0; i < 8; ++i) bits[i] = b & (128 >> i) ? '1' : '0';
    bits[8] = 0;
    LINE(2, "Byte %04X   0x%02X   %s   '%c'", t.pos, b, bits, printable(b));
    for (int i = 0; i < 3; i++) {
        int n = 1 << i;
        if (t.pos + n > t.size) {
            LINE(5 + i, "%2d-bit   Need %d more byte(s)", n * 8, t.pos + n - t.size);
            continue;
        }
        uint32_t value = 0;
        for (int j = 0; j < n; j++)
            value = (value << 8) | t.snapshot.bytes[t.pos + (t.big ? j : n - 1 - j)];
        int64_t sign = value;
        if (value & (1u << (8 * n - 1))) sign -= INT64_C(1) << (8 * n);
        LINE(5 + i, "U%-2d %10lu    S%-2d %11lld", n * 8, (unsigned long)value,
             n * 8, (long long)sign);
    }
}

static void log_view(struct view *v)
{
    int size = t.frozen ? t.size : t.count;
    int start = t.frozen ? t.pos : size > ROWS ? size - ROWS : 0;
    SET(v->title, "Serial timeline");
    SET(v->subtitle, "Elapsed ms since open    /    %s", t.frozen ? "Frozen view" : "Live");
    LINE(0, "        ms    Hex              Text");
    for (int i = 0; i < ROWS && start + i < size; i++) {
        const struct block *b = t.frozen ? &t.snapshot.rows[start + i] : entry(start + i);
        char data[3 * WIDTH], text[WIDTH + 1];
        hex(data, b->bytes, b->len, false);
        for (int j = 0; j < b->len; j++) text[j] = printable(b->bytes[j]);
        text[b->len] = 0;
        LINE(i + 1, "%10lu %s %-16s %s", (unsigned long)b->ms, b->tx ? "TX" : "RX", data, text);
        if (b->tx) v->highlight[i + 1] = UINT64_C(3) << 11;
    }
    if (!size) LINE(2, "Waiting for data...");
    LINE(9, "%s   %d/%d blocks%s", t.frozen ? "Follow" : "Freeze view",
         start + ROWS < size ? start + ROWS : size, size, t.wrapped ? "   Ring full" : "");
    SET(v->hint, "Arrows Scroll    A %s    B Back", t.frozen ? "Follow" : "Freeze view");
}

void terminal_view(struct view *v)
{
    v->selected = -1;
    if (t.page == TERMINAL_PRESETS) preset_view(v);
    else if (t.page == TERMINAL_DECODE) decode_view(v);
    else log_view(v);
}
