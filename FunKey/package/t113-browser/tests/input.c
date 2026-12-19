/* Exercise the actual evdev decoder with no device permissions. */
#include "../panel.c"
#include <assert.h>

static int reader;
static void expect(enum action action, int x, int y)
{
    struct action_event event;
    assert(read(reader, &event, sizeof(event)) == sizeof(event));
    assert(event.action == action && event.x == x && event.y == y);
}

static void quiet(void)
{
    struct pollfd p = {.fd=reader,.events=POLLIN};
    assert(poll(&p, 1, 0) == 0);
}

static void press(struct device *d, int code)
{
    button(d, (struct input_event){.type=EV_KEY, .code=code, .value=1});
}

int main(void)
{
    int fds[2];
    assert(pipe(fds) == 0);
    reader = fds[0]; channel = fds[1];
    unsigned char keys[(KEY_CNT+7)/8] = {0};
    int caps[] = {KEY_A, KEY_B, KEY_S, KEY_U, KEY_D, KEY_L, KEY_R, KEY_ENTER,
                  KEY_Q, KEY_W, KEY_E, KEY_SPACE, KEY_BACKSPACE};
    for (unsigned i = 0; i < sizeof(caps)/sizeof(*caps); ++i) {
        if (i == 8) assert(!typing_keyboard(keys));
        keys[caps[i]/8] |= 1u << (caps[i]%8);
    }
    assert(typing_keyboard(keys));
    struct device dev = {0};
    press(&dev, BTN_A); expect(SELECT_KEY,0,0);
    press(&dev, BTN_B); expect(BACK_KEY,0,0);
    dev.pmhid = true;
    press(&dev, BTN_A); expect(BACK_KEY,0,0);
    press(&dev, BTN_B); expect(SELECT_KEY,0,0);
    dev.pmhid = false; dev.keyboard = true;
    press(&dev, KEY_S); expect(TYPE,'s',0);
    press(&dev, KEY_LEFTSHIFT); press(&dev, KEY_A); expect(TYPE,'A',0);
    press(&dev, KEY_2); expect(TYPE,'@',0);
    press(&dev, KEY_ENTER); expect(TYPE,'\n',0);

    struct touch t = {.tracking=true, .slots=10, .range={{.maximum=539},{.maximum=619}}};
    int ids[SLOTS] = {0};
    for (int i = 0; i < t.slots; ++i) ids[i] = -1;
    t.down = active_slots(ids, t.slots);
    assert(t.down == 0);
    ids[9] = 0;
    assert(active_slots(ids, t.slots) == (1u << 9));
#define ABS_EVENT(c,v) contact(&t,(struct input_event){.type=EV_ABS, .code=(c), .value=(v)})
#define REPORT() contact(&t,(struct input_event){.type=EV_SYN,.code=SYN_REPORT})
    ABS_EVENT(ABS_MT_TRACKING_ID,1);
    ABS_EVENT(ABS_MT_POSITION_X,100);
    ABS_EVENT(ABS_MT_POSITION_Y,105);
    REPORT(); quiet();
    ABS_EVENT(ABS_MT_TRACKING_ID,-1); REPORT(); expect(TAP,100,105);
    ABS_EVENT(ABS_MT_TRACKING_ID,2); REPORT();
    ABS_EVENT(ABS_MT_POSITION_Y,155); REPORT(); expect(SCROLL,0,-50);
    ABS_EVENT(ABS_MT_TRACKING_ID,-1); REPORT(); quiet();
    ABS_EVENT(ABS_MT_TRACKING_ID,3); REPORT();
    ABS_EVENT(ABS_MT_SLOT,1); ABS_EVENT(ABS_MT_TRACKING_ID,4); REPORT();
    ABS_EVENT(ABS_MT_TRACKING_ID,-1); ABS_EVENT(ABS_MT_SLOT,0);
    ABS_EVENT(ABS_MT_TRACKING_ID,-1); REPORT(); quiet();
    ABS_EVENT(ABS_MT_TRACKING_ID,5); REPORT();
    ABS_EVENT(ABS_MT_TRACKING_ID,-1); REPORT(); expect(TAP,100,155);
    quiet();
}
