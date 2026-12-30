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

static void open_peer(int row)
{
    connections_tap(row);
    connections_tap(0);
    assert(connections_tick());
}

static void digits(const char *s)
{
    assert(connections_keyboard());
    for (; *s; s++) connections_tap(*s == '0' ? 10 : *s - '1');
}

static bool visible(const char *code)
{
    struct view v = show();
    if (strstr(v.title,code) || strstr(v.subtitle,code) || strstr(v.indicator,code) || strstr(v.hint,code))
        return true;
    for (int i=0; i<GAME_ROWS; i++)
        if (strstr(v.lines[i],code) || strstr(v.cards[i].detail,code)) return true;
    return false;
}

static void bluetooth(void)
{
    connections_enter(BLUETOOTH);
    assert(connections_tick());
    connections_tap(2);
    assert(connections_tick());
    open_peer(3);
    assert(!strcmp(show().cards[3].tag,"Connected")); /* PIN-free */

    open_peer(4);
    assert(connection_prompt().kind == PAIR_PIN);
    unsigned previous = connection_prompt().id;
    connections_tap(11); /* Empty PIN */
    assert(connections_keyboard());
    connections_tap(12); /* Alphanumeric entry */
    assert(show().keycaps[0][0] == 'a');
    connections_tap(0);
    connections_tap(36);
    assert(show().keycaps[0][0] == 'A');
    connections_tap(0);
    connections_tap(37);
    assert(show().keycaps[0][0] == '1');
    digits("123456789012345");
    assert(!strcmp(show().indicator, "16 / 16"));
    assert(strstr(show().hint, "maximum"));
    assert(!connections_key(WB_B));
    assert(connections_tick() && !show().cards[4].tag[0]);
    open_peer(4);
    connection_reply(previous, "0042"); /* A stale answer cannot accept a new request. */
    assert(connection_prompt().kind == PAIR_PIN);
    digits("1234");
    assert(!visible("1234"));
    connections_tap(11);
    assert(connections_tick() && !show().cards[4].tag[0]);
    assert(!strcmp(show().cards[3].tag,"Connected"));

    open_peer(4);
    digits("123");
    connections_tap(13); /* Clear */
    digits("0");
    connections_key(WB_A); /* Repeat zero via D-pad focus */
    digits("43");
    connections_tap(9); /* Delete */
    digits("2");
    assert(!visible("0042"));
    connections_tap(11);
    assert(connections_tick() && !strcmp(show().cards[4].tag,"Connected"));
    open_peer(4); /* Disconnect */
    connections_tap(2); /* Scan again */
    assert(connections_tick() && !strcmp(show().cards[4].tag,"Saved"));
    open_peer(4); /* Reconnect with the saved bond */
    assert(!connections_keyboard() && !strcmp(show().cards[4].tag,"Connected"));
    connections_tap(4);
    assert(!strcmp(show().cards[1].tag, "Trusted"));
    assert(!strcmp(show().cards[3].tag,"--")); /* Peripheral has no Battery1. */
    connections_tap(4);
    connections_tap(1);
    assert(connections_tick() && !show().cards[4].tag[0]);

    open_peer(5);
    assert(connection_prompt().kind == PAIR_PASSKEY);
    digits("012345");
    digits("6");
    assert(!strcmp(show().indicator, "6 / 6") && strstr(show().hint, "maximum"));
    assert(!visible("012345"));
    connections_key(WB_START);
    assert(connections_tick() && !strcmp(show().cards[5].tag,"Connected"));
    assert(strstr(show().cards[5].detail,"0%"));
    open_peer(6);
    assert(visible("001234") && show().selected == 0);
    connections_key(WB_A); /* Cancel by default */
    assert(connections_tick() && !show().cards[6].tag[0]);
    open_peer(6);
    connections_key(WB_DOWN);
    connections_key(WB_A);
    assert(connections_tick() && !strcmp(show().cards[6].tag,"Connected"));

    connections_key(WB_RIGHT); /* Second page */
    open_peer(0);
    assert(visible("000321"));
    for (int i=0; i<200; i++) connections_tick();
    connections_key(WB_RIGHT);
    assert(!strcmp(show().cards[0].tag,"Connected"));
    open_peer(1);
    assert(connection_prompt().kind == PAIR_AUTHORIZE);
    assert(!connections_key(WB_START));
    assert(connection_prompt().kind == PAIR_AUTHORIZE);
    connections_leave();
    assert(connection_prompt().kind == PAIR_NONE);
}

static void device_settings(void)
{
    connections_enter(BLUETOOTH);
    assert(connections_tick());
    assert(strstr(show().cards[3].detail, "83%"));
    connections_tap(3);
    connections_tap(3); /* Refresh battery. */
    assert(connections_tick() && !strcmp(show().cards[3].tag, "83%"));
    assert(!strcmp(show().cards[1].tag, "Trusted"));
    assert(!strcmp(show().cards[2].tag, "Off"));
    connections_tap(1);
    connections_tap(1);
    assert(connections_tick() && !strcmp(show().cards[1].tag, "Off"));
    connections_tap(0); /* Disconnect and reconnect without pairing again. */
    assert(connections_tick());
    open_peer(3);
    connections_tap(3);
    assert(!strcmp(show().cards[1].tag, "Off"));
    connections_tap(2); /* Never enable reconnect for an untrusted device. */
    assert(strstr(show().hint, "Trust") && !strcmp(show().cards[2].tag, "Off"));
    connections_tap(1);
    assert(show().selected == 0 && !strcmp(show().lines[0], "Cancel"));
    connections_key(WB_A);
    assert(!strcmp(show().cards[1].tag, "Off"));
    connections_tap(1);
    connections_tap(1);
    assert(connections_tick() && !strcmp(show().cards[1].tag, "Trusted"));
    assert(!strcmp(show().cards[2].tag, "Off"));
    connections_tap(2);
    assert(connections_tick() && !strcmp(show().cards[2].tag, "On"));
    connections_tap(0); /* Explicit disconnect takes precedence. */
    assert(connections_tick() && strstr(show().cards[3].detail, "Paused"));
    connections_leave();
    connections_maintain(30000);
    connections_enter(BLUETOOTH);
    assert(connections_tick() && !strcmp(show().cards[3].tag, "Saved"));
    connections_tap(0);
    assert(connections_tick() && !strcmp(show().lines[0], "Turn on"));
    assert(!visible("Pair DS4") && !connections_key(WB_START) && !connections_tick());
    connections_tap(0);
    assert(connections_tick());
    connections_leave();
    connections_maintain(60000);
    connections_enter(BLUETOOTH);
    assert(connections_tick() && !strcmp(show().cards[3].tag, "Connected"));
    assert(!strcmp(show().cards[5].tag, "Saved")); /* Trust alone does not opt in. */
    connections_tap(3);
    connections_tap(1);
    connections_tap(1);
    assert(connections_tick() && !strcmp(show().cards[1].tag, "Off"));
    assert(!strcmp(show().cards[2].tag, "Off")); /* Removing trust clears the opt-in. */
    connections_leave();
}

static void ds4_pairing(void)
{
    connections_enter(BLUETOOTH);
    assert(connections_tick() && visible("Pair DS4"));
    assert(!connections_key(WB_START) && visible("Starting DS4"));
    assert(connections_tick() && visible("SHARE + PS") && visible("45 s"));
    assert(show().selected == 1 && !connections_key(WB_A)); /* Refresh the device list. */
    assert(connections_tick() && visible("Pair DS4") && show().selected == 1);
    connections_key(WB_RIGHT);
    assert(!strcmp(show().lines[2], "Wireless Controller"));
    assert(!strcmp(show().cards[2].tag, "Connected"));
    connections_tap(2);
    assert(!strcmp(show().cards[1].tag, "Trusted"));
    assert(!strcmp(show().cards[2].tag, "On") && visible("during games"));
    assert(!connections_key(WB_START) && !connections_tick()); /* Details stay open. */
    connections_tap(0);
    assert(connections_tick());
    connections_leave();
    connections_maintain(90000);
    connections_enter(BLUETOOTH);
    assert(connections_tick());
    connections_key(WB_RIGHT);
    assert(!strcmp(show().cards[2].tag, "Saved") && visible("Paused"));
    connections_leave();
}

int main(void)
{
    connections_enter(WIFI);
    assert(connections_tick());
    assert(!visible("Pair DS4") && !connections_key(WB_START) && !connections_tick());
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
    bluetooth();
    device_settings();
    ds4_pairing();
    connections_enter(WIFI_SSH);
    assert(connections_tick() && !strcmp(show().lines[0],"Start Wi-Fi SSH"));
    connections_tap(0);
    assert(connections_tick() && !strcmp(show().lines[0],"Stop Wi-Fi SSH"));
    connections_tap(0);
    assert(connections_tick() && !strcmp(show().lines[0],"Start Wi-Fi SSH"));
    connections_tap(2);
    assert(connections_tick() && !strcmp(show().lines[0],"Cancel") && show().selected == 0);
    assert(strlen(show().cards[2].detail) == 50);
    connections_tap(2); /* A repeated tap on Import must never authorize. */
    assert(!strcmp(show().lines[0],"Cancel"));
    connections_key(WB_A);
    assert(!strcmp(show().lines[2],"Import public key"));
    connections_tap(2);
    assert(connections_tick() && !connections_key(WB_B));
    connections_tap(2);
    assert(connections_tick());
    connections_tap(1);
    assert(connections_tick() && strstr(show().hint,"authorized"));
    assert(!strcmp(show().lines[0],"Start Wi-Fi SSH"));
    connections_leave();
    connections_enter(USB_STORAGE);
    assert(connections_tick());
    connections_tap(1);
    assert(connections_tick() && connection_ftp_alive());
    assert(strstr(show().lines[1],":2121") && !connections_key(WB_B));
    connections_tap(0);
    assert(connections_tick() && !connection_ftp_alive() && storage_reclaimed());
    connections_tap(0);
    assert(connections_tick());
    assert(!connections_key(WB_B));
    connections_tap(0);
    assert(connections_tick());
    assert(connections_key(WB_B));
    connections_leave();
}
