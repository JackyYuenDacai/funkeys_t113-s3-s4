#include "connections.h"
#include <stdio.h>
#include <string.h>

#define SET(dst, ...) snprintf(dst, sizeof(dst), __VA_ARGS__)
static struct connections data;
static enum { LIST, DETAILS, PASSWORD, CONFIRM, TRUST_PROMPT, KEY_PROMPT } screen;
static int selected, peer, layout;
static int return_row;
static char return_address[18];
static bool busy, pairing, reclaiming, focus_refresh;
static struct pair_prompt prompt;
static char password[64];
static const char *const names[] = {"Wi-Fi", "Bluetooth", "USB & FTP", "SSH remote"};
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
    reclaiming = op == RECLAIM || op == FTP_STOP;
    focus_refresh = op == PAIR_DS4 ||
        (op == STATUS && screen == LIST && data.service == BLUETOOTH && data.powered && selected == 1);
    struct request r = {.service=data.service, .op=op, .enable=!data.powered};
    if (op == KEY_INSTALL) SET(r.fingerprint, "%s", data.fingerprint);
    if (screen == DETAILS || screen == CONFIRM || screen == TRUST_PROMPT) r.target = data.peers[peer];
    return_address[0] = 0;
    if (op == TRUST_DEVICE || op == AUTO_RECONNECT || (op == STATUS && screen == DETAILS)) {
        SET(return_address, "%s", r.target.address);
        return_row = op == TRUST_DEVICE ? 1 : selected;
        if (op == TRUST_DEVICE) r.enable = !r.target.trusted;
        if (op == AUTO_RECONNECT) r.enable = !r.target.auto_connect;
    }
    pairing = r.service == BLUETOOTH && op == JOIN && !r.target.saved;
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
        "Disconnecting...", "Forgetting...", "Sharing SD data...", "Remounting SD data...",
        "Updating device trust...", "Updating auto reconnect...",
        "Starting FTP...", "Stopping FTP...", "Reading public key...", "Authorizing key...",
        [PAIR_DS4] = "Starting DS4 pairing..."};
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
    if (pairing) connection_reply(0, NULL);
    if (busy) connection_finish();
    if (data.service == USB_STORAGE) {
        connection_ftp_stop();
        memset(&data, 0, sizeof data);
    }
    prompt = (struct pair_prompt){0};
    busy = pairing = false;
}

bool storage_reclaimed(void)
{
    return reclaiming && !busy && data.mounted && !data.shared;
}

bool connections_tick(void)
{
    if (!busy) {
        if (data.service == USB_STORAGE && *data.ftp_host && !connection_ftp_alive()) {
            run(FTP_STOP);
            return true;
        }
        return false;
    }
    if (connection_poll(&data)) {
        busy = pairing = false;
        prompt = (struct pair_prompt){0};
    } else if (pairing) {
        struct pair_prompt next = connection_prompt();
        if (next.id == prompt.id && next.entered == prompt.entered) return false;
        prompt = next;
        data.message[0] = 0;
    } else return false;
    selected = layout = 0;
    if (!busy && focus_refresh && data.powered) selected = 1; /* Repeated A refreshes without powering off. */
    if (!busy && data.service == WIFI_SSH && *data.fingerprint) screen = KEY_PROMPT;
    if (!busy && return_address[0] && data.service == BLUETOOTH && data.powered) {
        for (int i = 0; i < data.count; ++i) {
            if (!data.peers[i].saved || strcmp(data.peers[i].address, return_address)) continue;
            peer = i;
            screen = DETAILS;
            selected = return_row;
            break;
        }
    }
    erase();
    return true;
}

static bool code_entry(void) { return prompt.kind == PAIR_PIN || prompt.kind == PAIR_PASSKEY; }
static bool number_pad(void) { return code_entry() && !layout; }
bool connections_keyboard(void) { return screen == PASSWORD || code_entry(); }

static int rows(void)
{
    if (number_pad()) return prompt.kind == PAIR_PIN ? 15 : 12;
    if (code_entry()) return 40;
    if (prompt.id) return prompt.kind == PAIR_DISPLAY ? 1 : 2;
    if (screen == PASSWORD) return 40;
    if (screen == CONFIRM || screen == TRUST_PROMPT) return 2;
    if (screen == DETAILS) return !data.peers[peer].saved ? 1 : data.service == BLUETOOTH ? 5 : 2;
    if (data.service == WIFI_SSH) return screen == KEY_PROMPT ? 2 : 3;
    if (data.service == USB_STORAGE) return data.shared || !data.mounted ? 2 : 3;
    return data.powered ? 3 + data.count : 2;
}

static void respond(const char *answer)
{
    connection_reply(prompt.id, answer);
    prompt = (struct pair_prompt){0};
    erase();
    selected = layout = 0;
    SET(data.message, "%s", answer ? "Checking pairing..." : "Cancelling...");
}

static void pair_key(void)
{
    if (!code_entry()) {
        respond(selected == 1 ? "" : NULL);
        return;
    }
    size_t n = strlen(password), limit = prompt.kind == PAIR_PIN ? 16 : 6;
    bool pad = number_pad();
    data.message[0] = 0;
    if (selected == (pad ? 11 : 39)) {
        if (n) respond(password);
        else SET(data.message, "Enter a code first");
    } else if (selected == (pad ? 9 : 38)) {
        if (n) password[n-1] = 0;
    } else if (pad && selected == 14) respond(NULL);
    else if (pad && selected == 13) erase();
    else if ((pad && selected == 12) || (!pad && selected >= 36)) {
        layout = pad ? 1 : selected == 37 ? 0 : 3 - layout;
        selected = 0;
    } else if (n < limit) {
        password[n] = pad ? "123456789 0"[selected] : chars[layout-1][selected];
    } else SET(data.message, "Code at maximum length");
}

static void activate(void)
{
    if (prompt.id) { pair_key(); return; }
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
    if (screen == CONFIRM || screen == TRUST_PROMPT) {
        if (selected) run(screen == CONFIRM ? FORGET : TRUST_DEVICE);
        else { screen = DETAILS; selected = 0; }
        return;
    }
    if (screen == KEY_PROMPT) {
        if (selected) run(KEY_INSTALL);
        else { screen = LIST; selected = 2; }
        return;
    }
    if (screen == LIST) {
        if (data.service == WIFI_SSH && selected == 2) { run(KEY_PREVIEW); return; }
        if (data.service == USB_STORAGE) {
            if (*data.ftp_host) {
                if (selected == 0) run(FTP_STOP);
                else run(STATUS);
            } else if (data.shared || !data.mounted) run(selected ? STATUS : RECLAIM);
            else run(selected == 0 ? SHARE : selected == 1 ? FTP_START : STATUS);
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
    if (data.service == BLUETOOTH && selected == 1) {
        screen = TRUST_PROMPT;
        selected = 0;
        data.message[0] = 0;
    } else if (data.service == BLUETOOTH && selected == 2) {
        if (!p->trusted) SET(data.message, "Trust this device first");
        else run(AUTO_RECONNECT);
    } else if (data.service == BLUETOOTH && selected == 3) run(STATUS);
    else if (selected == 1 || selected == 4) { screen = CONFIRM; selected = 0; data.message[0] = 0; }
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
    if (pairing && key == WB_B) { respond(NULL); return false; }
    if (busy && !prompt.id) return false;
    if (key == WB_B) {
        erase();
        if (screen == KEY_PROMPT) { screen = LIST; selected = 2; return false; }
        if (screen == LIST) {
            if (*data.ftp_host) {
                SET(data.message, "Finish transfers and select Stop FTP");
                selected = 0;
                return false;
            }
            if (data.service != USB_STORAGE || (data.mounted && !data.shared)) return true;
            SET(data.message, "Eject on the PC, then reclaim storage");
        } else {
            selected = screen == DETAILS ? peer + 3 : 0;
            screen = screen == DETAILS ? LIST : DETAILS;
            data.message[0] = 0;
        }
    } else if (key == WB_A) activate();
    else if (code_entry() && key == WB_START) {
        selected = number_pad() ? 11 : 39;
        activate();
    } else if (key == WB_START && !busy && screen == LIST && data.service == BLUETOOTH && data.powered) {
        run(PAIR_DS4);
    } else {
        int n = rows(), step = 0;
        if (key == WB_UP || key == WB_DOWN) step = number_pad() ? 3 : connections_keyboard() ? 8 : 1;
        if (key == WB_LEFT || key == WB_RIGHT) step = !prompt.id && screen == LIST && n > GAME_ROWS ? GAME_ROWS : 1;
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
    if ((busy && !prompt.id) || index < 0 || index >= (connections_keyboard() ? 40 : GAME_ROWS)) return;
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

static void pair_view(struct view *v)
{
    const struct peer *p = &data.peers[peer];
    SET(v->subtitle, "%s  %.60s", p->address, p->name);
    v->selected = selected;
    if (code_entry()) {
        bool pin = prompt.kind == PAIR_PIN;
        SET(v->title, "%s", pin ? "Bluetooth PIN" : "Bluetooth passkey");
        SET(v->indicator, "%zu / %d", strlen(password), pin ? 16 : 6);
        if (!*data.message) SET(v->hint, "Code hidden     Start Pair     B Cancel");
        v->keyboard = true;
        v->number_pad = number_pad();
        if (v->number_pad) {
            static const char *const caps[] = {"1","2","3","4","5","6","7","8","9","Del","0","Pair","ABC","Clear","Back"};
            for (int i=0; i<rows(); ++i) SET(v->keycaps[i], "%s", caps[i]);
        } else {
            for (int i=0; i<36; ++i) SET(v->keycaps[i], "%c", chars[layout-1][i]);
            SET(v->keycaps[36], "%s", layout == 1 ? "ABC" : "abc");
            SET(v->keycaps[37], "123");
            SET(v->keycaps[38], "Del");
            SET(v->keycaps[39], "Pair");
        }
        return;
    }
    SET(v->hint, "A Select     B Cancel");
    card(v, 0, GI_BACK, "Cancel", "Stop pairing");
    if (prompt.kind == PAIR_DISPLAY) {
        SET(v->title, "Enter on the other device");
        card(v, 2, GI_PAD, prompt.code, "Type this code on the peripheral and press Enter");
        if (prompt.entered) SET(v->cards[2].tag, "%u typed", prompt.entered);
    } else if (prompt.kind == PAIR_COMPARE) {
        SET(v->title, "Compare codes");
        card(v, 1, GI_CHECK, "Codes match", "Confirm only if both devices show the same code");
        card(v, 2, GI_LAYER, prompt.code, "Bluetooth pairing code");
    } else {
        SET(v->title, "Confirm pairing");
        card(v, 1, GI_CHECK, "Allow pairing", "Only accept a device you recognize");
    }
}

void connections_view(struct view *v)
{
    bool wifi = data.service == WIFI;
    SET(v->title, "%s", names[data.service]);
    SET(v->subtitle, "%s", data.status);
    SET(v->hint, "%s", *data.message ? data.message : "A Select     B Back");
    v->selected = -1;
    if (prompt.id) { pair_view(v); return; }
    if (busy) {
        card(v, 0, GI_CLOCK, *data.message ? data.message : "Connecting device...", pairing ? "B Cancel" : "Please wait");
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
    } else if (screen == TRUST_PROMPT) {
        SET(v->title, "%s", p->trusted ? "Remove trust?" : "Trust device?");
        SET(v->subtitle, "%s  %.60s", p->address, p->name);
        card(v, 0, GI_BACK, "Cancel", "Keep current settings");
        card(v, 1, GI_WARN, p->trusted ? "Remove trust" : "Trust device", p->trusted ?
             "Also turn off auto reconnect" : "Allow service connections without asking again");
    } else if (screen == CONFIRM) {
        SET(v->subtitle, "Forget %.40s?", p->name);
        card(v, 0, GI_BACK, "Cancel", "Keep the saved connection");
        card(v, 1, GI_WARN, "Forget", "Remove this connection from the system");
    } else if (screen == DETAILS) {
        SET(v->subtitle, "%.48s", p->name);
        const char *action = p->connected ? "Disconnect" : p->saved ? "Connect" :
            !wifi ? "Pair and trust" : p->security == OPEN ? "Join open network" :
            p->security == PSK ? "Enter password" : "Unsupported network";
        card(v, 0, GI_PLAY, action, wifi || p->saved ? p->address : "Allow connections without prompting");
        if (!wifi && p->saved) {
            card(v, 1, p->trusted ? GI_CHECK : GI_LAYER, p->trusted ? "Remove trust" : "Trust device",
                 p->trusted ? "Also turns off auto reconnect" : "Allow service connections without prompting");
            SET(v->cards[1].tag, "%s", p->trusted ? "Trusted" : "Off");
            const char *detail = !p->trusted ? "Trust this device first" :
                p->auto_paused ? "Paused until Connect or a radio restart" :
                p->ds4 ? "Retry in Startup and during games" :
                "Retry in Startup after leaving Settings";
            card(v, 2, GI_REFRESH, "Auto reconnect", detail);
            SET(v->cards[2].tag, "%s", !p->auto_connect ? "Off" : p->auto_paused ? "Paused" : "On");
            card(v, 3, GI_BATTERY, "Peripheral battery", p->battery_valid ?
                 "Select to refresh" : "No reading available. Select to refresh.");
            if (p->battery_valid) SET(v->cards[3].tag, "%u%%", (unsigned)p->battery);
            else SET(v->cards[3].tag, "--");
            card(v, 4, GI_WARN, "Forget", "Remove the bond, trust and auto reconnect");
        } else if (p->saved) card(v, 1, GI_WARN, "Forget", "Remove saved connection");
    } else if (screen == KEY_PROMPT) {
        SET(v->title, "Allow root access?");
        SET(v->subtitle, "Compare the fingerprint with your PC before allowing access");
        card(v, 0, GI_BACK, "Cancel", "Leave authorized keys unchanged");
        card(v, 1, GI_WARN, "Authorize this key", "Grants root access whenever SSH is enabled");
        card(v, 2, GI_USB, "t113boy.pub", data.fingerprint);
        SET(v->hint, "On the PC run ssh-keygen -lf t113boy.pub");
    } else if (data.service == WIFI_SSH) {
        card(v, 0, GI_POWER, data.powered ? "Stop Wi-Fi SSH" : "Start Wi-Fi SSH",
             data.powered ? "Stops new logins. Existing shells stay open." : "Root access using your authorized key");
        SET(v->cards[0].tag,"%s",data.powered ? "On" : "Off");
        card(v, 1, GI_REFRESH, "Refresh", "Check the Wi-Fi listener on port 2222");
        card(v, 2, GI_USB, "Import public key", "Copy t113boy.pub to the USB drive, then reclaim storage");
        if (!*data.message) SET(v->hint,"USB SSH is separate. Wi-Fi SSH starts off after reboot.");
    } else if (data.service == USB_STORAGE) {
        if (*data.ftp_host) {
            SET(v->subtitle, "FTP over Wi-Fi     /     Keep this screen open");
            card(v, 0, GI_POWER, "Stop FTP", "Finish all transfers before stopping");
            SET(v->cards[0].tag, "Online");
            char url[48], login[48];
            SET(url, "ftp://%s:2121", data.ftp_host);
            SET(login, "Password   %s", data.ftp_password);
            card(v, 1, GI_WIFI, url, "Passive FTP     /     User   t113boy");
            card(v, 2, GI_LAYER, login, "Temporary password for this session only");
            if (!*data.message) SET(v->hint, "FTP is unencrypted. Use trusted Wi-Fi only.");
        } else if (data.shared || !data.mounted) {
            card(v, 0, GI_USB, "Reclaim storage", "Eject the disk on the PC first");
            card(v, 1, GI_REFRESH, "Refresh", "Reclaim SD data to enable FTP");
        } else {
            card(v, 0, GI_USB, "Share SD over USB", data.cable ?
                 "Give the PC control of the SD data" : "Connect a USB data cable first");
            card(v, 1, GI_WIFI, "Start FTP over Wi-Fi", "Read and write SD data on trusted Wi-Fi only");
            card(v, 2, GI_REFRESH, "Refresh", "Check USB and SD card status");
            if (!*data.message) SET(v->hint, "FTP sends passwords and files without encryption.");
        }
    } else {
        int start = selected / GAME_ROWS * GAME_ROWS;
        if (rows() > GAME_ROWS) {
            SET(v->indicator, "%d / %d", start / GAME_ROWS + 1, (rows()+GAME_ROWS-1)/GAME_ROWS);
            if (!*data.message) SET(v->hint, "Left / right changes page");
        }
        if (!wifi && data.powered && !*data.message)
            SET(v->hint, "%s     Start  Pair DS4", rows() > GAME_ROWS ? "Left / right  Page" : "A Select     B Back");
        for (int i=0; i<GAME_ROWS && i+start < rows(); i++) {
            int k = i+start;
            if (!k) card(v, i, GI_POWER, data.powered ? "Turn off" : "Turn on", names[data.service]);
            else if (k == 1) card(v, i, GI_REFRESH, "Refresh", "Check connection status");
            else if (k == 2) card(v, i, GI_SEARCH, "Scan", wifi ? "Find nearby networks" : "Find nearby devices");
            else {
                p = &data.peers[k-3];
                char detail[80];
                if (wifi && p->address[0]) SET(detail, "%s    %d dBm    %s", p->address, p->signal,
                    p->security == OPEN ? "Open" : p->security == PSK ? "WPA personal" : "Other");
                else if (wifi) SET(detail, "Saved network");
                else {
                    char level[12] = "";
                    if (p->battery_valid) SET(level, "   %u%%", (unsigned)p->battery);
                    SET(detail, "%s%s%s%s", p->address, p->trusted ? "   Trusted" : "",
                        !p->auto_connect ? "" : p->auto_paused ? "   Paused" : "   Auto", level);
                }
                card(v, i, p->connected ? GI_CHECK : wifi ? GI_WIFI : GI_BLUETOOTH, p->name, detail);
                SET(v->cards[i].tag, "%s", p->connected ? "Connected" : p->saved ? "Saved" : "");
            }
        }
    }
}
