#include "connections.h"
#include <stdio.h>
#include <string.h>

#define SET(dst, ...) snprintf(dst, sizeof(dst), __VA_ARGS__)
static struct connections data;
static enum { LIST, DETAILS, PASSWORD, CONFIRM } screen;
static int selected, peer, layout;
static bool busy;
static char password[64];
static const char *const names[] = {"Wi-Fi", "Bluetooth", "USB storage"};
static const char *const chars[] = {
    "abcdefghijklmnopqrstuvwxyz0123456789",
    "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789",
    "!@#$%^&*()-_=+[]{};:'\",.<>/?\\|`~0123"
};

static void erase(void)
{
    volatile char *p = password;
    for (size_t i = 0; i < sizeof(password); ++i) p[i] = 0;
}

static void run(enum operation op)
{
    struct request r = {.service=data.service, .op=op, .enable=!data.powered};
    if (screen != LIST) r.target = data.peers[peer];
    memcpy(r.password, password, sizeof(password));
    connection_start(&r);
    volatile char *p = r.password;
    for (size_t i = 0; i < sizeof(r.password); i++) p[i] = 0;
    erase();
    busy = true;
    screen = LIST;
    selected = 0;
    const char *messages[] = {"Checking status...", "Changing power...", "Scanning...",
        data.service == WIFI ? "Joining network..." : "Connecting device...",
        "Disconnecting...", "Forgetting...", "Sharing SD data...", "Remounting SD data..."};
    SET(data.message, "%s", messages[op]);
}

void connections_enter(enum service service)
{
    data = (struct connections){.service=service};
    screen = LIST;
    run(STATUS);
}

void connections_leave(void)
{
    erase();
    if (busy) connection_finish();
    busy = false;
}

bool connections_tick(void)
{
    if (!busy || !connection_poll(&data)) return false;
    busy = false;
    return true;
}

bool connections_keyboard(void) { return screen == PASSWORD; }

static int rows(void)
{
    if (screen == PASSWORD) return 40;
    if (screen == CONFIRM) return 2;
    if (screen == DETAILS) return data.peers[peer].saved ? 2 : 1;
    if (data.service == USB_STORAGE) return 2;
    return data.powered ? 3 + data.count : 2;
}

static void activate(void)
{
    if (screen == PASSWORD) {
        size_t n = strlen(password);
        data.message[0] = 0;
        if (selected == 36) layout = (layout + 1) % 3;
        else if (selected == 38) { if (n) password[n-1] = 0; }
        else if (selected == 39) {
            if (n < 8) SET(data.message, "Use 8 to 63 characters");
            else run(JOIN);
        } else if (n < 63) {
            password[n] = selected == 37 ? ' ' : chars[layout][selected];
        }
        return;
    }
    if (screen == CONFIRM) {
        if (selected) run(FORGET);
        else { screen = DETAILS; selected = 0; }
        return;
    }
    if (screen == LIST) {
        if (data.service == USB_STORAGE) {
            run(selected ? STATUS : data.mounted && !data.shared ? SHARE : RECLAIM);
            return;
        }
        if (selected == 0) { run(POWER); return; }
        if (selected == 1) { run(STATUS); return; }
        if (selected == 2) { run(SCAN); return; }
        peer = selected - 3;
        screen = DETAILS;
        selected = 0;
        data.message[0] = 0;
        return;
    }
    struct peer *p = &data.peers[peer];
    if (selected == 1) { screen = CONFIRM; selected = 0; }
    else if (p->connected) run(DROP_LINK);
    else if (data.service == WIFI && !p->saved && p->security == UNSUPPORTED)
        SET(data.message, "Requires a different authentication method");
    else if (data.service == WIFI && !p->saved && p->security == PSK) {
        erase();
        layout = selected = 0;
        screen = PASSWORD;
    } else run(JOIN);
}

bool connections_key(enum key key)
{
    if (busy) return false;
    if (key == WB_B) {
        erase();
        if (screen == LIST) {
            if (data.service != USB_STORAGE || (data.mounted && !data.shared)) return true;
            SET(data.message, "Eject on the PC, then reclaim storage");
        } else {
            selected = screen == DETAILS ? peer + 3 : 0;
            screen = screen == DETAILS ? LIST : DETAILS;
            data.message[0] = 0;
        }
    } else if (key == WB_A) activate();
    else {
        int n = rows(), step = 0;
        if (key == WB_UP || key == WB_DOWN) step = screen == PASSWORD ? 8 : 1;
        if (key == WB_LEFT || key == WB_RIGHT) step = screen == LIST && n > GAME_ROWS ? GAME_ROWS : 1;
        if (key == WB_LEFT || key == WB_UP) step = -step;
        if (step == GAME_ROWS || step == -GAME_ROWS) {
            int page = (selected / GAME_ROWS + (step > 0 ? 1 : -1));
            int pages = (n + GAME_ROWS - 1) / GAME_ROWS;
            selected = ((page + pages) % pages) * GAME_ROWS;
        } else selected = (selected + step + n) % n;
    }
    return false;
}

void connections_tap(int index)
{
    if (busy || index < 0 || index >= (connections_keyboard() ? 40 : GAME_ROWS)) return;
    int item = (connections_keyboard() ? 0 : selected / GAME_ROWS * GAME_ROWS) + index;
    if (item >= rows()) return;
    selected = item;
    activate();
}

static void card(struct view *v, int i, enum game_icon icon, const char *name, const char *detail)
{
    SET(v->lines[i], "%s", name);
    v->cards[i].icon = icon;
    SET(v->cards[i].detail, "%s", detail);
}

void connections_view(struct view *v)
{
    bool wifi = data.service == WIFI;
    SET(v->title, "%s", names[data.service]);
    SET(v->subtitle, "%s", data.status);
    SET(v->hint, "%s", *data.message ? data.message : "A Select     B Back");
    v->selected = -1;
    if (busy) {
        card(v, 0, GI_CLOCK, data.message, "Please wait");
        return;
    }
    struct peer *p = &data.peers[peer];
    v->selected = selected % GAME_ROWS;
    if (screen == PASSWORD) {
        v->keyboard = true;
        v->selected = selected;
        SET(v->title, "Wi-Fi password");
        SET(v->subtitle, "Network  %.32s", p->name);
        SET(v->indicator, "%zu / 63", strlen(password));
        if (!*data.message) SET(v->hint, "Password hidden     B Cancel");
        for (int i=0; i<36; ++i) SET(v->keycaps[i], "%c", chars[layout][i]);
        SET(v->keycaps[36], "%s", layout == 0 ? "ABC" : layout == 1 ? "#+=" : "abc");
        SET(v->keycaps[37], "Space");
        SET(v->keycaps[38], "Del");
        SET(v->keycaps[39], "Join");
    } else if (screen == CONFIRM) {
        SET(v->subtitle, "Forget %.40s?", p->name);
        card(v, 0, GI_BACK, "Cancel", "Keep the saved connection");
        card(v, 1, GI_WARN, "Forget", "Remove this connection from the system");
    } else if (screen == DETAILS) {
        SET(v->subtitle, "%.48s", p->name);
        const char *action = p->connected ? "Disconnect" : p->saved ? "Connect" :
            !wifi ? "Pair and connect" : p->security == OPEN ? "Join open network" :
            p->security == PSK ? "Enter password" : "Unsupported network";
        card(v, 0, GI_PLAY, action, wifi ? p->address : "Use a device in pairing mode without a PIN");
        if (p->saved) card(v, 1, GI_WARN, "Forget", "Remove saved connection");
    } else if (data.service == USB_STORAGE) {
        if (data.shared || !data.mounted)
            card(v, 0, GI_LAYER, "Reclaim storage", "Eject the disk on the PC first");
        else card(v, 0, GI_LAYER, "Share SD data", data.cable ?
            "Games and saves will be available to the PC" : "Connect a USB data cable first");
        card(v, 1, GI_REFRESH, "Refresh", "Check USB and SD card status");
    } else {
        int start = selected / GAME_ROWS * GAME_ROWS;
        if (rows() > GAME_ROWS) {
            SET(v->indicator, "%d / %d", start / GAME_ROWS + 1, (rows()+GAME_ROWS-1)/GAME_ROWS);
            if (!*data.message) SET(v->hint, "Left / right changes page");
        }
        for (int i=0; i<GAME_ROWS && i+start < rows(); i++) {
            int k = i+start;
            if (!k) card(v, i, GI_CPU, data.powered ? "Turn off" : "Turn on", names[data.service]);
            else if (k == 1) card(v, i, GI_REFRESH, "Refresh", "Check connection status");
            else if (k == 2) card(v, i, GI_SEARCH, "Scan", wifi ? "Find nearby networks" : "Find nearby devices");
            else {
                p = &data.peers[k-3];
                char detail[80];
                if (wifi && p->address[0]) SET(detail, "%s    %d dBm    %s", p->address, p->signal,
                    p->security == OPEN ? "Open" : p->security == PSK ? "WPA personal" : "Other");
                else SET(detail, "%s", wifi ? "Saved network" : p->address);
                card(v, i, p->connected ? GI_CHECK : GI_LAYER, p->name, detail);
                SET(v->cards[i].tag, "%s", p->connected ? "Connected" : p->saved ? "Saved" : "");
            }
        }
    }
}
