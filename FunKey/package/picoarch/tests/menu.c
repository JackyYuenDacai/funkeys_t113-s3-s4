/* Linux: cc -std=gnu11 -Wall -Wextra -Werror tests/menu.c -o /tmp/menu-test
 * Run /tmp/menu-test without a framebuffer, ROM or physical controller. */
#undef NDEBUG
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { EACTION_NONE, EACTION_MENU, IN_BINDTYPE_COUNT = 2 };
static bool allowed = true, should_quit, failed;
static int eaction, need_full_clear, state_slot, saves, loads, resets, flushes;
static unsigned occupied = 1;
static const char *message;
static bool state_allowed(void) { return allowed; }
static bool state_exists(int slot) { return occupied & (1u << slot); }
static void sram_write(void) { ++flushes; }
static void rtc_write(void) { ++flushes; }
static void toggle_fast_forward(int off) { assert(off == 1); }
static void reset(void) { ++resets; }
static struct { void (*retro_reset)(void); } current_core = {reset};
static int state_write(void)
{
    ++saves;
    if (failed) return -1;
    occupied |= 1u << state_slot;
    return 0;
}
static int state_read(void)
{
    assert(state_exists(state_slot));
    ++loads;
    return failed ? -1 : 0;
}
static void plat_video_set_msg(const char *msg, unsigned priority, unsigned ms)
{
    assert(priority && ms);
    message = msg;
}
#define PA_WARN(...) fprintf(stderr, __VA_ARGS__)
#define T113_MENU_DIR "."
#define T113_STARTUP "/proc/self/exe"
#include "../t113_menu.h"

static int sender;
static void send_packet(unsigned char op, unsigned char slot, size_t size)
{
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    strcpy(addr.sun_path, menu_socket);
    unsigned char msg[] = {op, slot, 'x'};
    assert(sendto(sender, msg, size, 0, (struct sockaddr *)&addr, sizeof(addr)) == (ssize_t)size);
}

static void check_slots(const char *flags)
{
    char data[10];
    int fd = open(menu_slots, O_RDONLY);
    assert(fd >= 0 && read(fd, data, sizeof(data)) == 9 && !memcmp(data, flags, 9));
    close(fd);
}

int main(int argc, char **argv)
{
    if (argc == 2)
        return strcmp(argv[1], "--game-menu") != 0;
    char dir[] = "/tmp/pico-menu-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    sender = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    assert(sender >= 0);
    t113_menu_init();
    struct stat st;
    assert(!stat(menu_socket, &st) && S_ISSOCK(st.st_mode) && (st.st_mode & 0777) == 0600);
    assert(fcntl(menu_fd, F_GETFL) & O_NONBLOCK);
    assert(fcntl(menu_fd, F_GETFD) & FD_CLOEXEC);
    check_slots("100000000");

    t113_menu_open();
    pid_t child = menu_child;
    t113_menu_open();
    assert(child > 0 && menu_child == child && flushes == 2);
    for (int i = 0; i < 1000 && menu_child; ++i) {
        t113_menu_step();
        usleep(1000);
    }
    assert(!menu_child && !message);

    /* Drop the PS and confirm that dismissed the UI, including a long hold.
     * Other controls must become usable before that hold ends. */
    send_packet('C', 0, 2);
    eaction = EACTION_MENU;
    for (int i = 0; i < 8; ++i) {
        int actions[] = {1, i < 5 ? 2 : 4};
        t113_menu_filter(actions);
        assert(!actions[0] && actions[1] == (i < 5 ? 0 : 4));
        t113_menu_step();
        assert(eaction == EACTION_NONE);
    }
    int released[] = {0, 0}, again[] = {1, 2};
    t113_menu_filter(released);
    t113_menu_step();
    t113_menu_filter(again);
    assert(again[0] == 1 && again[1] == 2);
    t113_menu_step();

    /* Queue during a libretro input poll, execute only after retro_run. */
    send_packet('S', 8, 2);
    t113_menu_filter(released);
    assert(saves == 0);
    t113_menu_step();
    assert(saves == 1 && state_slot == 8 && !strcmp(message, "State saved"));
    check_slots("100000001");
    send_packet('L', 0, 2);
    t113_menu_step();
    assert(loads == 1 && !state_slot && need_full_clear);

    send_packet('S', 99, 2);
    send_packet('S', 1, 1);
    send_packet('S', 1, 3);
    send_packet('S', 8, 2);
    send_packet('O', 2, 2);
    send_packet('R', 1, 2);
    send_packet('L', 2, 2);
    send_packet('?', 0, 2);
    for (int i = 0; i < 8; ++i) t113_menu_step();
    assert(!resets && saves == 1 && loads == 1 && !state_slot);

    send_packet('O', 0, 2);
    t113_menu_step();
    assert(saves == 2 && state_slot == 0 && !strcmp(message, "State saved"));

    char temp[sizeof(menu_slots) + 5];
    snprintf(temp, sizeof(temp), "%s.tmp", menu_slots);
    assert(!mkdir(temp, 0700));
    t113_menu_slots();
    assert(access(menu_slots, F_OK) && !rmdir(temp));

    failed = true;
    send_packet('S', 2, 2);
    t113_menu_step();
    assert(!state_slot && !strcmp(message, "Save failed"));
    check_slots("100000001");
    send_packet('L', 8, 2);
    t113_menu_step();
    assert(!state_slot && !strcmp(message, "Load failed"));
    allowed = false;
    send_packet('S', 8, 2);
    t113_menu_step();
    assert(access(menu_slots, F_OK) && saves == 3);
    send_packet('R', 0, 2);
    t113_menu_step();
    assert(resets == 1);
    should_quit = true;
    send_packet('R', 0, 2);
    t113_menu_step();
    assert(resets == 1);

    t113_menu_close();
    assert(access(menu_socket, F_OK) && access(menu_slots, F_OK));
    close(sender);
    assert(!chdir("/") && !rmdir(dir));
    puts("PicoArch overlay tests passed");
    return 0;
}
