#undef NDEBUG
#include <assert.h>
#include <string.h>
#include "controller.h"

static int last = -1;
static int menus;
void wb_key(enum key key) { last = key; }
void wb_system_menu(void) { ++menus; }

static struct view show(void)
{
    struct view v = {0};
    controller_view(&v);
    return v;
}

static void demo(void)
{
    controller_demo_button('M');
    assert(menus == 1);
    controller_enter();
    assert(controller_tick() && !controller_tick());
    assert(strstr(show().lines[0], "Demo"));
    controller_tap(1); /* Swap A and B */
    assert(strstr(show().lines[1], "< B >"));
    assert(strstr(show().lines[2], "< A >"));
    controller_tap(7);
    controller_demo_button('A'); /* Editor retains standard mapping. */
    assert(last == WB_A);
    controller_leave();
    controller_demo_button('A');
    assert(last == WB_B);
    controller_demo_button('B');
    assert(last == WB_A);
    controller_enter();
    controller_tap(5);
    controller_tap(5); /* Center */
    controller_key(WB_A); /* Need real movement */
    assert(strstr(show().lines[9], "No travel"));
    controller_key(WB_LEFT); controller_key(WB_A);
    controller_key(WB_LEFT); controller_key(WB_A);
    assert(strstr(show().lines[9], "opposite"));
    controller_key(WB_RIGHT); controller_key(WB_A);
    controller_key(WB_UP); controller_key(WB_A);
    controller_key(WB_DOWN); controller_key(WB_A);
    controller_key(WB_A); /* Released */
    assert(show().selected == 7 && strstr(show().lines[5], "Custom"));
    controller_key(WB_A);
    controller_leave();
    controller_init();
    controller_enter();
    assert(strstr(show().lines[5], "Custom"));
    controller_tap(6);
    assert(strstr(show().lines[1], "< A >"));
    assert(controller_key(WB_B)); /* Discard */
    controller_leave();
    controller_demo_button('A');
    assert(last == WB_B);
    controller_enter();
    controller_tap(6); controller_tap(7);
    controller_leave();
    controller_demo_button('A');
    assert(last == WB_A);
    controller_enter();
    for (int i = 0; i < 4; ++i) controller_tap(1);
    assert(strstr(show().lines[1], "< X >") && show().highlight[1]);
    assert(strstr(show().lines[2], "< B >") && !show().highlight[2]);
    assert(strstr(show().lines[3], "< Start >") && !show().highlight[3]);
    assert(strstr(show().lines[4], "< Menu >") && !show().highlight[4]);
    controller_tap(7);
    controller_leave();
    controller_demo_button('B');
    assert(last == WB_B);
    controller_demo_button('X');
    assert(last == WB_A);
}

static void raw(int fd, int x, int y)
{
    assert(controller_axis(fd, 0, x) == 0);
    assert(controller_axis(fd, 1, y) == 0);
    assert(!controller_key(WB_A));
}

int main(void)
{
    controller_init();
    demo();
    unsigned buttons = (1u << CTRL_BUTTONS) - 1;
    controller_attach(9, 2, "T113Boy", buttons, true, true);
    assert(!controller_needs_raw(9));
    controller_enter();
    controller_tap(0);
    assert(strstr(show().lines[0], "T113Boy"));
    controller_tap(5);
    assert(controller_needs_raw(9));
    controller_tap(5);
    assert(strstr(show().lines[9], "No stick"));
    raw(9, 530, 400);
    raw(9, 530, 400); /* Firmware exposing static axes */
    assert(strstr(show().lines[9], "No travel"));
    raw(9, 950, 400); /* Inverted X */
    raw(9, 110, 400);
    raw(9, 530, 20);
    raw(9, 530, 980);
    raw(9, 530, 980);
    assert(strstr(show().lines[9], "Release"));
    raw(9, 530, 400);
    controller_tap(7);
    controller_leave();
    assert(controller_needs_raw(9));
    assert(controller_axis(9, 0, 0) == 0);
    assert(controller_axis(9, 1, 0) == 0);
    assert(controller_axis(9, 0, 530) == 0);
    assert(controller_axis(9, 1, 400) == 0);
    assert(controller_axis(9, 0, 950) == -1000);
    assert(controller_axis(9, 0, 320) == 500);
    assert(controller_axis(9, 1, 1000) == 1000);
    controller_detach(9);
    controller_attach(4, 2, "T113Boy", buttons, true, true);
    assert(controller_needs_raw(4)); /* Reconnected using a new file descriptor */
    controller_enter(); controller_tap(0); controller_tap(5);
    controller_raw_lost(4);
    controller_tap(5);
    assert(strstr(show().lines[9], "No stick"));
    controller_detach(4); /* Cancel calibration on unplug */
    assert(strstr(show().lines[0], "Demo") && strstr(show().lines[9], "disconnected"));
    controller_attach(7, 3, "Digital", 3, false, false);
    controller_tap(0); controller_tap(5);
    assert(strstr(show().lines[9], "No analog"));
    controller_tap(4); /* No spare buttons */
    assert(strstr(show().lines[9], "No free"));
    controller_leave();
    return 0;
}
