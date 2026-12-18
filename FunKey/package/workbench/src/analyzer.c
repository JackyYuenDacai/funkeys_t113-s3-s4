/* CAN activity and one-shot triggers. The live monitor owns the capture
 * ring. Analysis needs only a bounded set of counters and last payloads. */
#include "analyzer.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define SET(dst, ...) snprintf(dst, sizeof(dst), __VA_ARGS__)
enum { IDS = 128, PAGE_SIZE = WB_ROWS - 2, BINS = 10, BIN_MS = 100, FLASH_MS = 600 };
enum field { FORMAT, ID, BYTE, VALUE, MASK, ARM, DISARM };

struct channel {
    unsigned id;
    bool extended, rtr, has_payload;
    unsigned char len, data_len, data[8], changed;
    uint32_t stamp[8];
    unsigned long long count;
    uint32_t bin_start;
    unsigned bin;
    uint16_t hits[BINS];
};

struct rule {
    bool extended;
    unsigned id;
    int byte; /* -1 matches any frame with this identifier, including RTR */
    unsigned value, mask;
};

static struct {
    struct channel ids[IDS];
    int count, selected;
    bool overflow, armed, trigger, from_summary, editing;
    struct rule active, draft;
    enum field field;
    int digit;
    unsigned original;
} a;

void analyzer_reset(void)
{
    memset(&a, 0, sizeof(a));
    a.active = (struct rule){.byte = -1, .mask = 255};
}

bool analyzer_armed(void) { return a.armed; }

static void disarm(void)
{
    a.armed = false;
    if (a.field == DISARM) a.field = ARM;
}

static bool valid(const struct wb_can_frame *f)
{
    return f && f->len <= 8 && f->id <= (f->extended ? 0x1fffffffu : 0x7ffu);
}

static bool matches(const struct rule *r, const struct wb_can_frame *f)
{
    if (r->extended != f->extended || r->id != f->id) return false;
    if (r->byte < 0) return true;
    return !f->rtr && (unsigned)r->byte < f->len &&
           !((f->data[r->byte] ^ r->value) & r->mask);
}

/* Keep discovery order stable even when the table fills. A trigger still
 * sees every frame, including identifiers outside the summary table. */
static struct channel *channel_for(const struct wb_can_frame *f, uint32_t now)
{
    for (int i = 0; i < a.count; i++) {
        struct channel *c = &a.ids[i];
        if (c->id == f->id && c->extended == f->extended) return c;
    }
    if (a.count == IDS) {
        a.overflow = true;
        return NULL;
    }
    struct channel *c = &a.ids[a.count++];
    c->id = f->id;
    c->extended = f->extended;
    c->bin_start = now;
    return c;
}

/* Unsigned subtraction also handles wrapping 32-bit ticks. Evict stale
 * bins on redraw as well as on arrival, so a silent ID decays to zero. */
static void expire(struct channel *c, uint32_t now)
{
    unsigned steps = (now - c->bin_start) / BIN_MS;
    if (steps >= BINS) {
        memset(c->hits, 0, sizeof(c->hits));
        c->bin_start = now;
        return;
    }
    for (unsigned i = 0; i < steps; i++) {
        c->bin = (c->bin + 1) % BINS;
        c->hits[c->bin] = 0;
        c->bin_start += BIN_MS;
    }
}

bool analyzer_push(const struct wb_can_frame *f, uint32_t now)
{
    if (!valid(f)) return false;
    struct channel *c = channel_for(f, now);
    if (c) {
        expire(c, now);
        if (c->hits[c->bin] < UINT16_MAX) c->hits[c->bin]++;
        c->count++;
        c->rtr = f->rtr;
        c->len = f->len;
        if (!f->rtr) {
            for (unsigned i = 0; i < f->len; i++) {
                if (c->has_payload && (i >= c->data_len || f->data[i] != c->data[i])) {
                    c->changed |= 1u << i;
                    c->stamp[i] = now;
                }
                c->data[i] = f->data[i];
            }
            c->data_len = f->len;
            c->has_payload = true;
        }
    }
    if (!a.armed || !matches(&a.active, f)) return false;
    disarm();
    return true;
}

static void identifier(char out[9], unsigned id, bool extended)
{
    snprintf(out, 9, extended ? "%08X" : "%03X", id);
}

static void channel_view(struct channel *c, struct view *v, int row, uint32_t now)
{
    expire(c, now);
    unsigned rate = 0;
    for (int i = 0; i < BINS; i++) rate += c->hits[i];
    char id[9];
    identifier(id, c->id, c->extended);
    char *s = v->lines[row];
    int col = snprintf(s, WB_COLS, "%-8s %5u   ", id, rate);
    if (c->rtr) {
        snprintf(s + col, WB_COLS - col, "RTR [%u]", (unsigned)c->len);
        return;
    }
    if (!c->len) snprintf(s + col, WB_COLS - col, "Empty");
    for (unsigned i = 0; i < c->len; i++) {
        snprintf(s + col, 4, "%02X ", (unsigned)c->data[i]);
        if ((c->changed & (1u << i)) && now - c->stamp[i] < FLASH_MS)
            v->highlight[row] |= UINT64_C(3) << col;
        else
            c->changed &= ~(1u << i);
        col += 3;
    }
}

static void summary_view(struct view *v, uint32_t now)
{
    SET(v->title, "CAN activity");
    SET(v->subtitle, "%s", a.overflow ? "Showing the first 128 IDs only" :
        "Last second   /   Changed bytes highlighted");
    SET(v->lines[0], "ID          Hz   0  1  2  3  4  5  6  7");
    if (!a.count) {
        SET(v->lines[3], "Waiting for frames...");
        SET(v->hint, "B Return to monitor");
        v->selected = -1;
        return;
    }
    int first = a.selected / PAGE_SIZE * PAGE_SIZE;
    for (int i = 0; i < PAGE_SIZE && first + i < a.count; i++)
        channel_view(&a.ids[first + i], v, i + 1, now);
    v->selected = a.selected - first + 1;
    SET(v->lines[9], "%d/%d    %llu frames   %s", a.selected + 1, a.count,
        a.ids[a.selected].count, a.armed ? "Armed" : "");
    SET(v->hint, "Up/Down Select    < > Page    A Trigger    B Back");
}

void analyzer_open(bool trigger)
{
    a.trigger = trigger;
    a.from_summary = a.editing = false;
    a.draft = a.active;
    a.field = ID;
}

static void choose_id(void)
{
    const struct channel *c = &a.ids[a.selected];
    analyzer_open(true);
    a.from_summary = true;
    a.draft = (struct rule){.id = c->id, .extended = c->extended, .byte = -1, .mask = 255};
    a.field = ARM;
}

static int digits(void)
{
    return a.field == ID ? (a.draft.extended ? 8 : 3) : 2;
}

static unsigned *edit_target(void)
{
    return a.field == ID ? &a.draft.id : a.field == VALUE ? &a.draft.value : &a.draft.mask;
}

static void trigger_view(struct view *v)
{
    char id[9];
    identifier(id, a.draft.id, a.draft.extended);
    SET(v->title, "CAN trigger");
    SET(v->subtitle, "Freeze capture on the next matching frame");
    SET(v->lines[FORMAT], "Format    < %s >", a.draft.extended ? "Extended 29-bit" : "Standard 11-bit");
    SET(v->lines[ID], "ID        %s", id);
    if (a.draft.byte < 0)
        SET(v->lines[BYTE], "Match     < ID only >");
    else {
        SET(v->lines[BYTE], "Match     < Data byte %d >", a.draft.byte);
        SET(v->lines[VALUE], "Value     %02X", a.draft.value);
        SET(v->lines[MASK], "Mask      %02X", a.draft.mask);
        SET(v->lines[7], "Only set mask bits must match.");
    }
    SET(v->lines[ARM], "%s", a.armed ? "Replace active trigger" : "Arm trigger");
    if (a.armed) {
        SET(v->lines[DISARM], "Disarm trigger");
        identifier(id, a.active.id, a.active.extended);
        if (a.active.byte < 0)
            SET(v->lines[9], "Armed    %s    ID only", id);
        else
            SET(v->lines[9], "Armed    %s   D%d & %02X = %02X", id, a.active.byte,
                a.active.mask, a.active.value & a.active.mask);
    }
    v->selected = a.field;
    if (a.editing) {
        v->highlight[a.field] = UINT64_C(1) << (10 + a.digit);
        SET(v->hint, "< > Digit    Up/Down Edit    A Done    B Undo");
    } else SET(v->hint, "Up/Down Select    < > Change    A Choose    B Back");
}

void analyzer_view(struct view *v, uint32_t now)
{
    if (a.trigger) trigger_view(v);
    else summary_view(v, now);
}

static void edit_digit(enum key k)
{
    unsigned *target = edit_target();
    if (k == WB_A || k == WB_B) {
        if (k == WB_B) *target = a.original;
        a.editing = false;
    } else if (k == WB_LEFT || k == WB_RIGHT) {
        a.digit = (a.digit + digits() + (k == WB_LEFT ? -1 : 1)) % digits();
    } else if (k == WB_UP || k == WB_DOWN) {
        unsigned shift = (digits() - 1 - a.digit) * 4;
        unsigned mask = a.field == ID && !a.digit ? (a.draft.extended ? 1 : 7) : 15;
        unsigned nibble = ((*target >> shift) + (k == WB_UP ? 1u : 15u)) & mask;
        *target = (*target & ~(mask << shift)) | (nibble << shift);
    }
}

static bool selectable(int field)
{
    if (field < FORMAT || field > DISARM) return false;
    if (field == VALUE || field == MASK) return a.draft.byte >= 0;
    return field != DISARM || a.armed;
}

bool analyzer_key(enum key k)
{
    int step = k == WB_LEFT || k == WB_UP ? -1 : 1;
    if (!a.trigger) {
        if (k == WB_B || k == WB_START) return true;
        if (!a.count) return false;
        if (k == WB_A) choose_id();
        else if (k == WB_LEFT || k == WB_RIGHT) {
            int pages = (a.count + PAGE_SIZE - 1) / PAGE_SIZE;
            a.selected = (a.selected / PAGE_SIZE + pages + step) % pages * PAGE_SIZE;
        } else a.selected = (a.selected + a.count + step) % a.count;
    } else if (a.editing) {
        edit_digit(k);
    } else if (k == WB_B || k == WB_START) {
        if (!a.from_summary) return true;
        analyzer_open(false);
    } else if (k == WB_UP || k == WB_DOWN) {
        int n = DISARM + 1;
        do a.field = (a.field + n + step) % n; while (!selectable(a.field));
    } else if (a.field == FORMAT) {
        a.draft.extended = !a.draft.extended;
        if (!a.draft.extended) a.draft.id &= 0x7ffu;
    } else if (a.field == BYTE) {
        a.draft.byte = (a.draft.byte + 1 + 9 + step) % 9 - 1;
    } else if (k == WB_A && a.field == DISARM) {
        disarm();
        return true;
    } else if (k == WB_A && a.field == ARM) {
        a.armed = true;
        a.active = a.draft;
        return true;
    } else if (a.field == ID || a.field == VALUE || a.field == MASK) {
        a.editing = true;
        a.original = *edit_target();
        a.digit = digits() - 1;
    }
    return false;
}

bool analyzer_tap(int row)
{
    if (!a.trigger) {
        if (row < 1 || row > PAGE_SIZE) return false;
        int pos = a.selected / PAGE_SIZE * PAGE_SIZE + row - 1;
        if (pos < a.count) {
            a.selected = pos;
            choose_id();
        }
    } else if (a.editing) {
        if (row == (int)a.field) edit_digit(WB_A);
    } else if (selectable(row)) {
        a.field = row;
        return analyzer_key(WB_A);
    }
    return false;
}

int analyzer_csv(const struct wb_can_frame *f, char *dst, size_t cap)
{
    if (!dst || (f && !valid(f))) return -EINVAL;
    int n;
    if (!f) {
        n = snprintf(dst, cap, "time,id,format,rtr,dlc,d0,d1,d2,d3,d4,d5,d6,d7\n");
    } else {
        char id[9];
        identifier(id, f->id, f->extended);
        n = snprintf(dst, cap, "%.15s,0x%s,%s,%u,%u", f->time, id,
                     f->extended ? "EXT" : "STD", (unsigned)f->rtr, f->len);
        for (unsigned i = 0; i < 8; i++) {
            if (n < 0 || (size_t)n >= cap) return -ENOSPC;
            if (!f->rtr && i < f->len)
                n += snprintf(dst + n, cap - n, ",0x%02X", (unsigned)f->data[i]);
            else
                n += snprintf(dst + n, cap - n, ",");
        }
        if (n < 0 || (size_t)n + 2 > cap) return -ENOSPC;
        dst[n++] = '\n';
        dst[n] = '\0';
    }
    return n < 0 || (size_t)n >= cap ? -ENOSPC : n;
}
