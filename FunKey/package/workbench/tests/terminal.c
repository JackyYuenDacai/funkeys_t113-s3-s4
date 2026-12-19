#ifdef NDEBUG
#undef NDEBUG
#endif
#include "terminal.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static unsigned char tx[8];
static char csv[TERMINAL_EXPORT_CAP];

#ifndef WB_PC
/* Exercise the SD branches with an in-memory file, no physical storage. */
static unsigned char file[36];
static int read_status = -ENOENT, write_status;
int wb_settings_read(const char *name, void *buf, size_t size)
{
    assert(!strcmp(name, "serial-presets-v1") && size == sizeof(file));
    if (!read_status) memcpy(buf, file, size);
    return read_status;
}
int wb_settings_write(const char *name, const void *buf, size_t size)
{
    assert(!strcmp(name, "serial-presets-v1") && size == sizeof(file));
    if (write_status) return write_status;
    memcpy(file, buf, size);
    read_status = 0;
    return 0;
}
#endif

static struct view view(void)
{
    struct view v = {0};
    terminal_view(&v);
    return v;
}

static void key(enum key k) { assert(terminal_key(k, tx) == 0); }

static void commands(void)
{
    terminal_reset();
    terminal_open(TERMINAL_PRESETS);
    assert(terminal_tap(1, tx) == 4 && !memcmp(tx, "AT\r\n", 4));
    assert(terminal_tap(4, tx) == 0);
    key(WB_UP);
    key(WB_RIGHT);
    key(WB_DOWN);
    key(WB_RIGHT);
    key(WB_UP);
    key(WB_UP);
#ifndef WB_PC
    write_status = -ENOSPC;
    key(WB_A);
    assert(strstr(view().lines[9], "Cannot save"));
    write_status = 0;
#endif
    key(WB_A);
    assert(terminal_key(WB_A, tx) == 2 && tx[0] == 0x1f && tx[1] == 0x20);
    key(WB_RIGHT);
    key(WB_DOWN);
    key(WB_B); /* Discard edits. */
    assert(terminal_key(WB_A, tx) == 2 && tx[1] == 0x20);
    assert(terminal_key(WB_B, tx) == -1);
    terminal_reset();
    terminal_open(TERMINAL_PRESETS);
    assert(terminal_tap(4, tx) == 2 && tx[0] == 0x1f && tx[1] == 0x20);
    assert(!terminal_tap(8, tx)); /* Edit slot via touch. */
    assert(view().highlight[2] == (UINT64_C(1) << 4));
    key(WB_LEFT);
    key(WB_LEFT);
    assert(!terminal_tap(5, tx));
    assert(terminal_key(WB_A, tx) == 1 && tx[0] == 0x1f);
    assert(!terminal_tap(7, tx));
    key(WB_LEFT); /* Wrap to byte eight. */
    key(WB_UP);
    key(WB_A);
    assert(terminal_key(WB_A, tx) == 8 && tx[7] == 1);
    assert(terminal_export(csv, sizeof(csv)) == 0); /* No actual transmissions. */
#ifndef WB_PC
    file[0] = 255;
    terminal_open(TERMINAL_PRESETS);
    assert(strstr(view().lines[9], "Cannot read"));
    assert(!terminal_tap(4, tx));
    assert(terminal_tap(2, tx) == 5 && !memcmp(tx, "ATI\r\n", 5));
#endif
}

static void inspector(void)
{
    terminal_reset();
    terminal_open(TERMINAL_DECODE);
    assert(strstr(view().lines[0], "No bytes"));
    const unsigned char data[] = {0x80, 0x01, 0x02, 0xff};
    terminal_log(false, data, 2, 30);
    terminal_log(true, "A", 1, 33);
    terminal_log(false, data + 2, 2, 36);
    assert(strstr(view().lines[0], "No bytes")); /* Live data leaves the snapshot stable. */
    assert(!terminal_tap(9, tx)); /* Refresh. */
    struct view v = view();
    assert(v.highlight[0] == (UINT64_C(3) << 8));
    assert(strstr(v.lines[2], "10000000"));
    assert(strstr(v.lines[5], "-128"));
    assert(strstr(v.lines[6], "384"));
    assert(strstr(v.lines[7], "4278321536"));
    key(WB_A);
    assert(strstr(view().lines[6], "-32767"));
    assert(strstr(view().lines[7], "2147549951"));
    assert(strstr(view().lines[7], "-2147417345"));
    key(WB_DOWN);
    assert(strstr(view().lines[5], "255"));
    assert(strstr(view().lines[6], "Need 1"));
    assert(strstr(view().lines[7], "Need 3"));
    key(WB_START);
    assert(strstr(view().lines[2], "'A'"));
    assert(terminal_key(WB_B, tx) == -1);
}

static void timeline(void)
{
    terminal_reset();
    terminal_log(true, "AT\r\n", 4, 5);
    terminal_log(false, "=,\"\x00\xff", 5, 37);
    size_t n = terminal_export(csv, sizeof(csv));
    assert(n && n == strlen(csv));
    assert(!strcmp(csv, "elapsed_ms,dir,hex,text\n"
                       "5,TX,41 54 0D 0A,\"|AT..\"\n"
                       "37,RX,3D 2C 22 00 FF,\"|=,\"\"..\"\n"));
    assert(!terminal_export(csv, n) && !csv[0]);
    assert(terminal_export(csv, n + 1) == n);
    terminal_open(TERMINAL_LOG);
    assert(strstr(view().lines[1], "5 TX 41540D0A"));
    assert(view().highlight[1] && !view().highlight[2]);
    key(WB_A);
    unsigned char quotes[512 * 8];
    memset(quotes, '"', sizeof(quotes));
    terminal_log(false, quotes, sizeof(quotes), UINT32_MAX);
    assert(strstr(view().lines[1], "5 TX 41540D0A"));
    assert(!terminal_tap(9, tx)); /* Follow live traffic again. */
    assert(strstr(view().lines[1], "4294967295 RX"));
    key(WB_LEFT);
    assert(strstr(view().lines[9], "504/512"));
    n = terminal_export(csv, sizeof(csv));
    assert(n && n == strlen(csv) && !strstr(csv, ",TX,"));
    int rows = 0;
    for (size_t i = 0; i < n; i++) if (csv[i] == '\n') ++rows;
    assert(rows == 513);
    terminal_reset();
    assert(!terminal_export(csv, sizeof(csv)));
}

int main(void)
{
    commands();
    inspector();
    timeline();
    return 0;
}
