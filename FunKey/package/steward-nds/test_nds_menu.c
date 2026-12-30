/* Host Linux test. No SDL, ROM, hardware, or privileged paths. */
#define _GNU_SOURCE
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>

#define T113_MENU_DIR "."
#define T113_STARTUP "/bin/false"
#define KEY_BIT_MENU 14
#define KEY_BIT_SELECT 12
#define KEY_BIT_START 13
#define MAX_PATH 255
static struct game { char user_root_path[1024], gamecard_name[1024]; } game = {".", "Test"};
static struct { struct game *system; } myhook = {&game};
static struct { char state_path[MAX_PATH]; } myconfig;
static struct { int state_busy; } myvideo;
static int saved = -1, loaded = -1;
static void save_state(int slot) { saved = slot; }
static void load_state(int slot) { loaded = slot; }

#include "t113_nds_menu.h"

static void send_packet(unsigned char op, unsigned char slot, int length, bool accepted)
{
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    strcpy(addr.sun_path, panel_socket);
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    assert(fd >= 0);
    unsigned char msg[3] = {op, slot, 0}, command[3];
    assert(sendto(fd, msg, length, 0, (void *)&addr, sizeof(addr)) == length);
    close(fd);
    assert(panel_receive(command) == accepted);
    if (accepted) panel_apply(command[0], command[1]);
}

int main(void)
{
    const unsigned menu = 1u << KEY_BIT_MENU;
    const unsigned select = 1u << KEY_BIT_SELECT;
    const unsigned start = 1u << KEY_BIT_START;
    assert(!panel_hotkey(menu, false));
    assert(panel_hotkey(0, false) && panel_requested);
    panel_requested = false;
    for (int i = 0; i < 12; ++i) {
        assert(!panel_hotkey(menu, false));
        assert(!panel_hotkey(menu | (1u << i), false));
        assert(!panel_hotkey(menu, false));
        assert(!panel_hotkey(0, false) && !panel_requested);
    }
    assert(panel_hotkey(menu | start, false));
    assert(!panel_hotkey(0, false));
    assert(panel_hotkey(menu | select, false));
    assert(!panel_hotkey(0, false));
    assert(panel_hotkey(select | start, true));
    assert(!panel_hotkey(0, true));
    char tmp[] = "/tmp/nds-panel-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp));
    assert(panel_slot(0) < 0);
    assert(!mkdir("savestates", 0700));
    assert(!close(open("savestates/Test_8.dss", O_CREAT | O_EXCL | O_WRONLY, 0600)));
    panel_init();
    assert(panel_fd >= 0);
    struct stat st;
    assert(!lstat(panel_socket, &st) && S_ISSOCK(st.st_mode) && !(st.st_mode & 0077));
    char mask[9];
    int fd = open(panel_slots, O_RDONLY);
    assert(fd >= 0 && read(fd, mask, 9) == 9 && !memcmp(mask, "000000001", 9));
    close(fd);
    send_packet('R', 0, 2, false);
    send_packet('L', 9, 2, false);
    send_packet('O', 8, 3, false);
    send_packet('C', 0, 2, true);
    send_packet('O', 0, 2, true);
    send_packet('S', 8, 2, true);
    send_packet('L', 0, 2, true);
    assert(saved == -1 && loaded == -1);
    send_packet('O', 8, 2, true);
    send_packet('L', 8, 2, true);
    assert(saved == 8 && loaded == 8);
    myvideo.state_busy = 1;
    send_packet('S', 0, 2, true);
    assert(saved == 8);
    myvideo.state_busy = 0;
    send_packet('S', 0, 2, true);
    assert(saved == 0);
    assert(!unlink("savestates/Test_8.dss"));
    send_packet('O', 8, 2, true);
    assert(saved == 0);
    assert(!symlink("nonexistent", "savestates/Test_0.dss"));
    assert(panel_slot(0) < 0);
    panel_publish();
    assert(access(panel_slots, F_OK));
    assert(!unlink("savestates/Test_0.dss"));
    strcpy(myconfig.state_path, ".");
    assert(panel_slot(8) == 0);
    strcpy(game.gamecard_name, "invalid/path");
    assert(panel_slot(8) < 0);
    panel_open();
    assert(panel_child > 0);
    for (int tries = 0; tries < 200 && panel_child; ++tries) {
        unsigned char command[3];
        usleep(5000);
        if (panel_receive(command)) assert(!command[0]);
    }
    assert(!panel_child);
    panel_close();
    assert(access(panel_socket, F_OK));
    assert(!rmdir("savestates") && !chdir("/") && !rmdir(tmp));
    puts("DraStic panel tests passed");
}
