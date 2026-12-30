#define _GNU_SOURCE
#include "overlay.h"
#include "legacy_games.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef WB_PICO_PATH
#define WB_PICO_PATH "/run/t113-pico-%d"
#endif
#ifndef WB_LEGACY_PATH
#define WB_LEGACY_PATH "/run/t113-legacy-%d"
#endif

enum engine { UNKNOWN, FRONTEND, PICO, DRASTIC, MIYOO, CLASSIC };

static enum engine classify(const char *exe)
{
    if (!strcmp(exe, "/usr/games/picoarch") ||
        !strcmp(exe, "/usr/games/picoarch (deleted)")) return PICO;
    if (!strcmp(exe, "/usr/games/drastic/drastic")) return DRASTIC;
    if (!strcmp(exe, "/usr/lib/miyoo64/ld-linux-armhf.so.3")) return MIYOO;
    if (legacy_game_exe(exe)) return CLASSIC;
    if (!strcmp(exe, "/usr/bin/gmenu2x") || !strcmp(exe, "/usr/games/retrofe"))
        return FRONTEND;
    return UNKNOWN;
}

static enum engine identify(int pid, bool *patched)
{
    char path[64], exe[256] = {0};
    snprintf(path, sizeof path, "/proc/%d/exe", pid);
    if (pid <= 1 || readlink(path, exe, sizeof(exe)-1) <= 0) return UNKNOWN;
    if (patched) *patched = legacy_menu_installed(exe);
    return classify(exe);
}

int overlay_target(void)
{
    /* A game can run without Startup and without a PID file. A stale
     * PID recorded for a different session must not override its request. */
    int pid = getppid();
    enum engine parent = identify(pid, NULL);
    if (parent != UNKNOWN && parent != FRONTEND) return pid;
    FILE *f = fopen("/run/funkey.pid", "r");
    if (!f) return -1;
    char extra;
    bool ok = fscanf(f, "%9d %c", &pid, &extra) == 1 && pid > 1;
    fclose(f);
    if (!ok || identify(pid, NULL) == UNKNOWN) return -1;
    const char *requested = getenv("T113_GAME_PID");
    if (requested) {
        char expected[16];
        snprintf(expected, sizeof expected, "%d", pid);
        if (strcmp(expected, requested)) return -1;
    }
    return pid;
}

static char process_state(int pid, int *parent)
{
    char path[64], state = 0;
    snprintf(path, sizeof(path), "/proc/%d/status", pid);
    FILE *f = fopen(path, "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            if (sscanf(line, "State: %c", &state) == 1 && !parent) break;
            if (parent && sscanf(line, "PPid: %d", parent) == 1) break;
        }
        fclose(f);
    }
    return state;
}

/* The bridge checks the active VT and build marker. A missing bridge
 * or an older binary still gets the supervised controls below. */
bool overlay_route(int pid)
{
    bool patched = false;
    if (pid <= 1 || pid == getppid() || getenv("T113_GAME_PID") ||
        identify(pid, &patched) != CLASSIC || !patched) return false;
    char number[16];
    snprintf(number, sizeof number, "%d", pid);
    pid_t child = fork();
    if (!child) {
        execl("/usr/bin/t113-ds4-legacy", "t113-ds4-legacy", "--menu", number, (char *)NULL);
        _exit(127);
    }
    if (child < 0) return false;
    int status;
    pid_t rc;
    do rc = waitpid(child, &status, 0); while (rc < 0 && errno == EINTR);
    return rc == child && WIFEXITED(status) && !WEXITSTATUS(status);
}

static bool can_return(int pid)
{
    int parent = 0;
    if (process_state(pid, &parent) != 'T' || parent <= 1) return false;
    char path[64], exe[256] = {0};
    snprintf(path, sizeof(path), "/proc/%d/exe", parent);
    if (readlink(path, exe, sizeof(exe)-1) < 0) return false;
    return !strcmp(exe, "/usr/bin/funkey-workbench") ||
           !strcmp(exe, "/usr/bin/funkey-workbench (deleted)");
}

static int read_slots(const struct overlay_session *s)
{
    char path[128], flags[11];
    snprintf(path, sizeof path, s->legacy ? WB_LEGACY_PATH ".slots" : WB_PICO_PATH ".slots", s->pid);
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    ssize_t n = fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ||
                (st.st_mode & 0022) ? -1 : read(fd, flags, sizeof flags);
    close(fd);
    if (n != 9 && !(n == 10 && flags[9] == '\n')) return -1;
    int mask = 0;
    for (int i = 0; i < 9; ++i) {
        if (flags[i] == '1') mask |= 1 << i;
        else if (flags[i] != '0') return -1;
    }
    return mask;
}

/* Connect once before showing any state actions. A stale socket file left
 * by a crashed game cannot advertise slots or receive a later command. */
static void attach_game(struct overlay_session *s, enum engine kind)
{
    s->can_exit = kind != FRONTEND && kind != UNKNOWN;
    s->legacy = kind == CLASSIC;
    if (kind != PICO && kind != DRASTIC && kind != CLASSIC) return;
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    snprintf(addr.sun_path, sizeof addr.sun_path,
             s->legacy ? WB_LEGACY_PATH ".sock" : WB_PICO_PATH ".sock", s->pid);
    struct stat st;
    if (lstat(addr.sun_path, &st) || !S_ISSOCK(st.st_mode) ||
        st.st_uid != geteuid() || (st.st_mode & 0077)) return;
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return;
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr)) {
        close(fd);
        return;
    }
    s->fd = fd;
    s->slots = read_slots(s);
    s->reset = kind != DRASTIC;
}

int overlay_pause(int pid, struct overlay_session *s)
{
    if (pid <= 1 || overlay_target() != pid) return -1;
    char state = process_state(pid, NULL);
    if ((state != 'R' && state != 'S') || kill(pid, SIGSTOP)) return -1;
    for (int i = 0; i < 50; ++i) {
        if (process_state(pid, NULL) == 'T') {
            enum engine kind = identify(pid, NULL);
            if (kind == UNKNOWN || overlay_target() != pid) break;
            *s = (struct overlay_session){.pid = pid, .fd = -1, .slots = -1,
                                          .home = kind != FRONTEND && can_return(pid)};
            attach_game(s, kind);
            return 0;
        }
        usleep(5000);
    }
    kill(pid, SIGCONT);
    return -1;
}

static bool send_action(const struct overlay_session *s, int action)
{
    if (s->fd < 0) return action == 0;
    unsigned char msg[2] = {'C', 0};
    if (action == 3 && s->legacy) msg[0] = 'Q';
    else if (action == 30 && s->reset) msg[0] = 'R';
    else if (action != 0) {
        if (action < 10 || action > 28 || action == 19 ||
            s->slots < 0 || s->slots != read_slots(s)) return false;
        msg[1] = action % 10;
        bool occupied = s->slots & (1 << msg[1]);
        if (action >= 20 && !occupied) return false;
        msg[0] = action >= 20 ? 'L' : occupied ? 'O' : 'S';
    }
    return send(s->fd, msg, sizeof msg, 0) == sizeof msg;
}

static bool request_exit(const struct overlay_session *s, const char *path)
{
    if (!s->can_exit) return false;
    if (s->home) {
        if (!can_return(s->pid)) return false;
        int fd = open(path, O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC, 0600);
        if (fd < 0) return false;
        close(fd);
    }
    /* Patched FunKey menus own their native quit/save path. Other SDL
     * games receive their usual quit signal and are never force-killed. */
    bool ok = s->legacy && s->fd >= 0 ? send_action(s, 3) : !kill(s->pid, SIGTERM);
    if (!ok && s->home) unlink(path);
    return ok;
}

int overlay_finish(struct overlay_session *s, int action, bool quit)
{
    char path[128];
    snprintf(path, sizeof path, WB_RETURN_PATH, s->pid);
    bool valid = overlay_target() == s->pid && process_state(s->pid, NULL) == 'T';
    bool ok = valid && (quit ? request_exit(s, path) :
                        action != 3 && send_action(s, action));
    if (!ok && valid) send_action(s, 0);
    if (s->fd >= 0) close(s->fd);
    if (kill(s->pid, SIGCONT) && errno != ESRCH) ok = false;
    if (!ok) {
        fprintf(stderr, "Could not deliver game menu action\n");
        return -1;
    }
    if (!quit) return 0;
    for (int i = 0; i < 60; ++i) {
        usleep(50000);
        if (overlay_target() != s->pid || process_state(s->pid, NULL) == 'Z') return 0;
    }
    if (s->home) unlink(path);
    fprintf(stderr, "Emulator did not exit, leaving the session running\n");
    return -1;
}
