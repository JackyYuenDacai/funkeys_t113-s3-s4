#undef NDEBUG
#include <assert.h>
#include <string.h>
#include "connections.h"

static struct view show(void)
{
    struct view v = {0};
    connections_view(&v);
    return v;
}
int main(void)
{
    connections_enter(WIFI);
    assert(connections_tick());
    connections_tap(2);
    assert(connections_tick());
    connections_tap(3);
    connections_tap(0);
    assert(connections_keyboard());
    connections_tap(39);
    assert(strstr(show().hint,"8 to 63"));
    connections_tap(36);
    assert(!strcmp(show().keycaps[0],"A"));
    connections_tap(36);
    assert(!strcmp(show().keycaps[0],"!"));
    for (int i = 0; i<8; i++) connections_tap(i);
    assert(!strstr(show().subtitle, "!@#"));
    connections_tap(39);
    assert(connections_tick());
    assert(!strcmp(show().cards[3].tag,"Connected"));
    connections_tap(3);
    connections_tap(1);
    connections_tap(1);
    assert(connections_tick() && !show().cards[3].tag[0]);
    connections_leave();
    connections_enter(BLUETOOTH);
    assert(connections_tick());
    connections_tap(2);
    assert(connections_tick());
    connections_tap(3);
    connections_tap(0);
    assert(connections_tick() && !strcmp(show().cards[3].tag,"Connected"));
    connections_leave();
    connections_enter(USB_STORAGE);
    assert(connections_tick());
    connections_tap(0);
    assert(connections_tick());
    assert(!connections_key(WB_B));
    connections_tap(0);
    assert(connections_tick());
    assert(connections_key(WB_B));
    connections_leave();
}
