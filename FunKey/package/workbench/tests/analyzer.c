#ifdef NDEBUG
#undef NDEBUG
#endif
#include "analyzer.h"

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static struct wb_can_frame sample(void)
{
    return (struct wb_can_frame){
        .id = 0x120, .len = 3, .data = {0x12, 0x34, 0x56}, .time = "12:34:56.789"
    };
}

static struct view show(uint32_t now)
{
    struct view v = {.selected = -1};
    analyzer_view(&v, now);
    for (int i = 0; i < WB_ROWS; i++) assert(strlen(v.lines[i]) <= 44);
    return v;
}

static unsigned rate(const char *line)
{
    unsigned n;
    assert(sscanf(line, "%*s %u", &n) == 1);
    return n;
}

static void activity(void)
{
    analyzer_reset();
    analyzer_open(false);
    const uint32_t t = UINT32_MAX - 150u;
    assert(show(t).selected == -1);
    struct wb_can_frame f = sample();
    assert(!analyzer_push(&f, t));
    assert(!show(t).highlight[1]);
    f.data[1]++;
    analyzer_push(&f, t + 200u);
    analyzer_push(&f, t + 220u);
    f.extended = true;
    analyzer_push(&f, t + 220u);
    struct view v = show(t + 220u);
    assert(rate(v.lines[1]) == 3 && rate(v.lines[2]) == 1);
    assert(strstr(v.lines[2], "00000120"));
    assert(!v.highlight[2]);
    char *p = strstr(v.lines[1], "12 35 56");
    assert(p && v.highlight[1] == (UINT64_C(3) << (p + 3 - v.lines[1])));
    assert(!show(t + 800u).highlight[1]);
    assert(rate(show(t + 1000u).lines[1]) == 2);
    assert(rate(show(t + 1200u).lines[1]) == 0);
    f.rtr = true;
    analyzer_push(&f, t + 1300u);
    v = show(t + 1300u);
    assert(rate(v.lines[2]) == 1 && strstr(v.lines[2], "RTR [3]"));
    assert(!v.highlight[2]);
    f.extended = f.rtr = false;
    f.len = 8;
    analyzer_push(&f, t + 1400u);
    v = show(t + 1400u);
    assert(v.highlight[1] && !v.highlight[2]);
    assert(analyzer_key(WB_B));
}

static void trigger(void)
{
    analyzer_reset();
    struct wb_can_frame f = sample();
    analyzer_push(&f, 0);
    analyzer_open(false);
    assert(!analyzer_tap(1)); /* use the selected ID */
    assert(!analyzer_tap(2)); /* match byte 0 */
    assert(!analyzer_tap(3)); /* edit value */
    assert(show(0).highlight[3]);
    analyzer_key(WB_LEFT);
    analyzer_key(WB_UP);
    analyzer_key(WB_A);
    assert(strstr(show(0).lines[3], "10"));
    analyzer_tap(4);
    analyzer_key(WB_UP);
    analyzer_key(WB_A);
    assert(strstr(show(0).lines[4], "F0"));
    assert(analyzer_tap(5) && analyzer_armed());

    analyzer_open(true);
    analyzer_key(WB_A);
    analyzer_key(WB_UP);
    assert(strstr(show(0).lines[1], "121"));
    assert(!analyzer_key(WB_B)); /* roll back only this edit */
    assert(strstr(show(0).lines[1], "120"));
    assert(analyzer_key(WB_B) && analyzer_armed());
    f.len = 0;
    assert(!analyzer_push(&f, 1)); /* missing byte */
    f.len = 3;
    f.rtr = true;
    assert(!analyzer_push(&f, 2)); /* no payload */
    f.rtr = false;
    f.extended = true;
    assert(!analyzer_push(&f, 3)); /* same numeric ID, different format */
    f.extended = false;
    f.data[0] = 0x20;
    assert(!analyzer_push(&f, 4));
    f.data[0] = 0x1f;
    assert(analyzer_push(&f, 5));
    assert(!analyzer_armed() && !analyzer_push(&f, 6)); /* one shot */

    analyzer_open(true);
    assert(analyzer_tap(5) && analyzer_armed());
    analyzer_open(true);
    analyzer_tap(0);
    assert(analyzer_tap(6) && !analyzer_armed());
    assert(!analyzer_push(&f, 7));
    analyzer_open(false);
    analyzer_key(WB_DOWN);
    analyzer_key(WB_A); /* extended ID, no payload requirement */
    assert(analyzer_key(WB_A) && analyzer_armed());
    assert(!analyzer_push(&f, 8));
    f.extended = f.rtr = true;
    assert(analyzer_push(&f, 9));
}

static void capacity(void)
{
    analyzer_reset();
    analyzer_open(true);
    analyzer_tap(0); /* extended */
    analyzer_key(WB_DOWN); /* identifier */
    analyzer_key(WB_A);
    for (int i = 0; i < 8; i++) {
        analyzer_key(WB_DOWN);
        analyzer_key(WB_LEFT);
    }
    analyzer_key(WB_A);
    assert(strstr(show(0).lines[1], "1FFFFFFF"));
    analyzer_key(WB_DOWN);
    analyzer_key(WB_DOWN); /* ID only skips value and mask fields */
    assert(analyzer_key(WB_A) && analyzer_armed());
    struct wb_can_frame f = sample();
    for (unsigned i = 0; i < 200; i++) {
        f.id = i;
        assert(!analyzer_push(&f, 0));
    }
    analyzer_open(false);
    assert(strstr(show(0).subtitle, "128"));
    analyzer_key(WB_RIGHT);
    assert(strstr(show(0).lines[1], "008"));
    analyzer_key(WB_LEFT);
    analyzer_key(WB_UP);
    assert(strstr(show(0).lines[8], "07F"));
    assert(!analyzer_tap(-1) && !analyzer_tap(9));
    f.extended = true;
    f.id = 0x1fffffff;
    assert(analyzer_push(&f, 1)); /* overflow must not block triggers */
    analyzer_reset();
    assert(!analyzer_armed() && show(0).selected == -1);
}

static void csv(void)
{
    char s[96];
    struct wb_can_frame f = sample();
    int n = analyzer_csv(NULL, s, sizeof(s));
    assert(n == (int)strlen(s) && !strcmp(s, "time,id,format,rtr,dlc,d0,d1,d2,d3,d4,d5,d6,d7\n"));
    n = analyzer_csv(&f, s, sizeof(s));
    assert(n == (int)strlen(s));
    assert(!strcmp(s, "12:34:56.789,0x120,STD,0,3,0x12,0x34,0x56,,,,,\n"));
    assert(analyzer_csv(&f, s, n + 1) == n);
    assert(analyzer_csv(&f, s, n) == -ENOSPC);
    assert(analyzer_csv(&f, s, 0) == -ENOSPC);
    f.extended = f.rtr = true;
    assert(analyzer_csv(&f, s, sizeof(s)) > 0);
    assert(!strcmp(s, "12:34:56.789,0x00000120,EXT,1,3,,,,,,,,\n"));
    f.len = 9;
    assert(analyzer_csv(&f, s, sizeof(s)) == -EINVAL);
    assert(!analyzer_push(&f, 0));
    f.len = 8;
    f.id = 0x20000000;
    assert(analyzer_csv(&f, s, sizeof(s)) == -EINVAL);
}

int main(void)
{
    activity();
    trigger();
    capacity();
    csv();
    puts("CAN analyzer checks passed");
    return 0;
}
