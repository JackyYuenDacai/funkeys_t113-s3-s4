/* Exercise the actual supervisor with private sockets and a child fixture.
 * No display, game, controller, or system PID file is touched. */
#define _GNU_SOURCE
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#define WB_PICO_PATH "./pico-%d"
#define WB_LEGACY_PATH "./classic-%d"

static int fixture;
static const char *executable;
static ssize_t test_link(const char *path, char *out, size_t size)
{
    char expected[64];
    snprintf(expected, sizeof expected, "/proc/%d/exe", fixture);
    if (!fixture || strcmp(path, expected) || strlen(executable) >= size) return -1;
    strcpy(out, executable);
    return strlen(out);
}
#define readlink test_link
#define getppid() fixture
#include "../src/overlay.c"
#undef readlink
#undef getppid

static void slots(const char *path, const char *flags)
{
    FILE *f = fopen(path, "w");
    assert(f && fputs(flags, f) >= 0 && !fclose(f));
    assert(!chmod(path, 0600));
}

static void receive(int fd, char action, int slot)
{
    unsigned char buf[8];
    assert(recv(fd, buf, sizeof buf, MSG_DONTWAIT) == 2);
    assert(buf[0] == action && buf[1] == slot);
}

static void protocol(enum engine engine)
{
    const bool legacy = engine == CLASSIC;
    const char *flags = legacy ? "classic-42.slots" : "pico-42.slots";
    struct sockaddr_un addr = {.sun_family=AF_UNIX};
    strcpy(addr.sun_path, legacy ? "./classic-42.sock" : "./pico-42.sock");
    int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
    assert(fd >= 0 && !bind(fd, (struct sockaddr *)&addr, sizeof addr));
    struct overlay_session s = {.pid = 42, .fd = -1, .slots = -1};
    assert(!chmod(addr.sun_path, 0666));
    attach_game(&s, engine);
    assert(s.fd < 0 && !s.reset && !send_action(&s, 10));
    assert(!chmod(addr.sun_path, 0600));
    attach_game(&s, engine);
    assert(s.fd >= 0 && s.slots < 0 && s.reset == (engine != DRASTIC));
    assert(send_action(&s, 0));
    receive(fd, 'C', 0);
    assert(!send_action(&s, 10) && !send_action(&s, 20));
    assert(send_action(&s, 30) == s.reset);
    if (s.reset) receive(fd, 'R', 0);
    assert(send_action(&s, 3) == legacy);
    if (legacy) receive(fd, 'Q', 0);
    slots(flags, "10x000000");
    assert(read_slots(&s) == -1);
    slots(flags, "00000000");
    assert(read_slots(&s) == -1);
    slots(flags, "100000001");
    s.slots = read_slots(&s);
    assert(s.slots == 257);
    assert(!send_action(&s, 19) && !send_action(&s, 29) && !send_action(&s, 31));
    assert(!send_action(&s, 21));
    for (int i = 0; i < 9; ++i) {
        assert(send_action(&s, 10+i));
        receive(fd, i == 0 || i == 8 ? 'O' : 'S', i);
    }
    assert(send_action(&s, 28));
    receive(fd, 'L', 8);
    slots(flags, "110000001");
    assert(!send_action(&s, 11) && !send_action(&s, 20));
    close(s.fd);
    close(fd);
    s = (struct overlay_session){.pid = 42, .fd = -1, .slots = -1};
    attach_game(&s, engine);
    assert(s.fd == -1 && !s.reset && s.slots == -1); /* stale files */
    assert(!unlink(flags) && !unlink(addr.sun_path));
}

static void supervise(void)
{
    /* Only the direct parent's path is stubbed. The pause, process status,
     * command delivery, SIGCONT and child exit are real. */
    int notify[2];
    assert(!pipe(notify));
    executable = "/usr/games/gpsp";
    fixture = fork();
    assert(fixture >= 0);
    if (!fixture) {
        close(notify[0]);
        int fd = socket(AF_UNIX, SOCK_DGRAM, 0);
        struct sockaddr_un addr = {.sun_family=AF_UNIX};
        snprintf(addr.sun_path, sizeof addr.sun_path, WB_LEGACY_PATH ".sock", getpid());
        assert(fd >= 0 && !bind(fd, (struct sockaddr *)&addr, sizeof addr));
        assert(!chmod(addr.sun_path, 0600));
        char path[96];
        snprintf(path, sizeof path, WB_LEGACY_PATH ".slots", getpid());
        slots(path, "000000000");
        alarm(5);
        for (int i = 0; i < 3; ++i) {
            assert(write(notify[1], "!", 1) == 1);
            unsigned char buf[3];
            assert(recv(fd, buf, sizeof buf, 0) == 2);
            assert(buf[0] == "CSQ"[i] && buf[1] == (i == 1 ? 8 : 0));
        }
        assert(!unlink(path) && !unlink(addr.sun_path));
        _exit(0);
    }
    close(notify[1]);
    for (int i = 0; i < 3; ++i) {
        char ready;
        assert(read(notify[0], &ready, 1) == 1);
        struct overlay_session s;
        assert(overlay_target() == fixture && !overlay_route(fixture));
        assert(overlay_pause(fixture+1, &s) < 0);
        assert(!overlay_pause(fixture, &s));
        assert(s.reset && s.slots == 0 && s.can_exit && !s.home);
        assert(!overlay_finish(&s, i == 1 ? 18 : 0, i == 2));
    }
    int status;
    assert(waitpid(fixture, &status, 0) == fixture && WIFEXITED(status) && !WEXITSTATUS(status));
    close(notify[0]);
}

int main(void)
{
    char dir[] = "/tmp/game-overlay-XXXXXX";
    assert(mkdtemp(dir) && !chdir(dir));
    assert(classify("/usr/games/picoarch") == PICO);
    assert(classify("/usr/games/drastic/drastic") == DRASTIC);
    assert(classify("/usr/lib/miyoo64/ld-linux-armhf.so.3") == MIYOO);
    assert(classify("/usr/games/gnuboy") == CLASSIC);
    assert(classify("/usr/games/sdlretro") == CLASSIC);
    assert(classify("/mnt/gpsp") == UNKNOWN);
    struct overlay_session s = {.pid=42, .fd=-1, .slots=-1};
    attach_game(&s, FRONTEND);
    assert(!s.can_exit && !s.reset && s.fd == -1);
    attach_game(&s, MIYOO);
    assert(s.can_exit && !s.reset && s.fd == -1);
    protocol(PICO);
    protocol(DRASTIC);
    protocol(CLASSIC);
    supervise();
    assert(!chdir("/") && !rmdir(dir));
    return 0;
}
