/* No framebuffer, controller or real emulator required. The same binary
 * plays the supervisor in the child and sends a reply to the adapter. */
#define _GNU_SOURCE
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>

typedef int SDL_Event;
#define SDL_KEYDOWN 2
#define SDL_JOYBUTTONDOWN 10
#define SDL_GETEVENT 2
#define SDL_EVENTMASK(type) (1u << (type))

static int pumps;
static void SDL_PumpEvents(void) { ++pumps; }
static int SDL_PeepEvents(SDL_Event *events, int n, int action, unsigned mask)
{
    assert(events && n > 0 && action == SDL_GETEVENT);
    assert(mask == (SDL_EVENTMASK(SDL_KEYDOWN) | SDL_EVENTMASK(SDL_JOYBUTTONDOWN)));
    return 0;
}

#define T113_MENU_DIR "."
#define T113_STARTUP "/proc/self/exe"
#include "../legacy_menu.h"

static int occupied(int slot)
{
    assert(slot >= 0 && slot < 9);
    return slot == 0 || slot == 8;
}

static int supervisor(void)
{
    struct sockaddr_un addr = { .sun_family = AF_UNIX };
    char path[108];
    struct stat st;
    snprintf(addr.sun_path, sizeof addr.sun_path, "./t113-legacy-%ld.sock", (long)getppid());
    snprintf(path, sizeof path, "./t113-legacy-%ld.slots", (long)getppid());
    const char *reply = getenv("T113_TEST_REPLY");
    assert(reply && reply[0]);
    if (reply[0] == 'F') {
        assert(t113_slot_file(path) == 0 && t113_slot_file(addr.sun_path) < 0);
        assert(!rmdir(addr.sun_path));
        return 0;
    }
    assert(!lstat(addr.sun_path, &st) && S_ISSOCK(st.st_mode) && !(st.st_mode & 077));
    if (reply[0] == 'N') {
        assert(t113_slot_file(path) == 0);
        return 0;
    }
    assert(t113_slot_file(path) == 1);
    char flags[10] = {0};
    FILE *f = fopen(path, "r");
    assert(f && fread(flags, 1, sizeof flags, f) == 9 && !fclose(f));
    assert(!strcmp(flags, "100000001"));
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    assert(fd >= 0);
    unsigned char msg[3] = {(unsigned char)reply[0], (unsigned char)(reply[1] - '0'), 0};
    int bytes = reply[2] == '+' ? 3 : 2;
    assert(sendto(fd, msg, bytes, 0, (struct sockaddr *)&addr, sizeof addr) == bytes);
    close(fd);
    if (reply[0] == 'Q') {
        /* A real supervisor waits for the game's normal exit. */
        for (int i = 0; i < 100 && !access(addr.sun_path, F_OK); ++i) usleep(5000);
        assert(access(addr.sun_path, F_OK));
    }
    return reply[2] == '!' ? 1 : 0;
}

static void request(const char *reply, int expected, int expected_slot)
{
    assert(!setenv("T113_TEST_REPLY", reply, 1));
    int slot = -1, before = pumps;
    assert(t113_game_menu(reply[0] == 'N' ? NULL : occupied, &slot) == expected);
    assert(slot == expected_slot);
    assert(pumps == before + (expected != 'Q'));
    if (expected == 'Q') {
        int status;
        assert(waitpid(-1, &status, 0) > 0 && WIFEXITED(status) && !WEXITSTATUS(status));
    }
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--game-menu")) return supervisor();
    char dir[] = "/tmp/t113-legacy-XXXXXX", sock[108];
    assert(mkdtemp(dir) && !chdir(dir));
    snprintf(sock, sizeof sock, "./t113-legacy-%ld.sock", (long)getpid());
    assert(!mkdir(sock, 0700));
    request("F0", 'C', -1); /* No socket still launches basic controls. */
    request("N0", 'C', -1);
    request("C0", 'C', -1);
    request("S3", 'S', 3);
    request("S0", 'C', -1);
    request("O0", 'S', 0);
    request("O2", 'C', -1);
    request("L1", 'C', -1);
    request("L8", 'L', 8);
    request("L9", 'C', -1);
    request("L8!", 'C', -1);
    request("S3+", 'C', -1);
    request("R1", 'C', -1);
    request("R0", 'R', -1);
    request("Q0", 'Q', -1);
    int slot = -1;
    unsigned char stale[2] = {'S', 8};
    assert(t113_check_action(stale, 0, occupied, &slot) == 'C' && slot == -1);
    assert(!chdir("/") && !rmdir(dir));
    return 0;
}
