/* Synchronous adapter for the FunKey SDL 1.2 emulators. Call this in
 * place of their in-game menu loop, on the game's own thread. */
#ifndef T113_LEGACY_MENU_H
#define T113_LEGACY_MENU_H

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#ifndef T113_MENU_DIR
#define T113_MENU_DIR "/run"
#endif
#ifndef T113_STARTUP
#define T113_STARTUP "/usr/bin/t113boy-startup"
#endif

/* Treat an unreadable state as unknown, never as a free slot. */
static inline int t113_slot_file(const char *path)
{
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    return S_ISREG(st.st_mode) ? 1 : -1;
}

static int t113_slot_mask(int (*used)(int))
{
    int mask = 0;
    if (!used) return -1;
    for (int i = 0; i < 9; ++i) {
        int occupied = used(i);
        if (occupied < 0) return -1;
        if (occupied) mask |= 1 << i;
    }
    return mask;
}

static int t113_publish_slots(const char *path, int (*used)(int))
{
    int mask = t113_slot_mask(used);
    if (mask < 0) return -1;
    char flags[9];
    for (int i = 0; i < 9; ++i) flags[i] = (mask & (1 << i)) ? '1' : '0';
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    ssize_t n = write(fd, flags, sizeof flags);
    if (!close(fd) && n == sizeof flags) return mask;
    unlink(path);
    return -1;
}

/* A fresh save must still be empty. Only 'O' carries overwrite consent. */
static int t113_check_action(const unsigned char *msg, int mask, int (*used)(int), int *slot)
{
    int op = msg[0], index = msg[1];
    if (op == 'R' || op == 'Q') return index == 0 ? op : 'C';
    if ((op != 'S' && op != 'O' && op != 'L') || index >= 9 || mask < 0) return 'C';
    int expected = op != 'S';
    if (!!(mask & (1 << index)) != expected || used(index) != expected) return 'C';
    *slot = index;
    return op == 'O' ? 'S' : op;
}

static int t113_wait_for_menu(pid_t child, int fd, unsigned char msg[3])
{
    struct pollfd pfd = { fd, POLLIN, 0 };
    int status = 0;
    if (fd < 0) {
        while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
        return 0;
    }
    ssize_t n = -1;
    for (;;) {
        /* The supervisor sends Q before SIGCONT, then waits for the game
         * to quicksave and exit. Don't wait for the supervisor in that case. */
        if (n < 0) n = recv(fd, msg, 3, MSG_DONTWAIT);
        if (n == 2 && msg[0] == 'Q' && !msg[1]) return 1;
        pid_t done = waitpid(child, &status, WNOHANG);
        if (done == child) {
            if (!WIFEXITED(status) || WEXITSTATUS(status)) return 0;
            if (n < 0) n = recv(fd, msg, 3, MSG_DONTWAIT);
            return n == 2;
        }
        if (done < 0 && errno != EINTR) return 0;
        poll(&pfd, n < 0 ? 1 : 0, 20);
    }
}

static int t113_game_menu(int (*used)(int), int *slot)
{
    struct sockaddr_un addr;
    char slots[108];
    memset(&addr, 0, sizeof addr);
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof addr.sun_path, T113_MENU_DIR "/t113-legacy-%ld.sock", (long)getpid());
    snprintf(slots, sizeof slots, T113_MENU_DIR "/t113-legacy-%ld.slots", (long)getpid());

    /* When IPC is unavailable, the launcher still offers basic controls. */
    unlink(addr.sun_path);
    unlink(slots);
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd >= 0) {
        mode_t previous = umask(0177);
        int rc = bind(fd, (struct sockaddr *)&addr, sizeof addr);
        umask(previous);
        if (rc) {
            close(fd);
            fd = -1;
        }
    }
    int mask = fd >= 0 ? t113_publish_slots(slots, used) : -1;
    pid_t child = fork();
    if (!child) {
        execl(T113_STARTUP, "t113boy-startup", "--game-menu", (char *)NULL);
        _exit(127);
    }
    unsigned char msg[3] = {0};
    int ok = child > 0 && t113_wait_for_menu(child, fd, msg);
    if (fd >= 0) close(fd);
    unlink(addr.sun_path);
    unlink(slots);

    /* Discard presses from navigating the panel, but keep SDL_QUIT and
     * all releases so buttons held before opening it can be released. */
    if (child > 0 && msg[0] != 'Q') {
        SDL_Event ignored[16];
        SDL_PumpEvents();
        while (SDL_PeepEvents(ignored, 16, SDL_GETEVENT,
                              SDL_EVENTMASK(SDL_KEYDOWN) | SDL_EVENTMASK(SDL_JOYBUTTONDOWN)) == 16) {}
    }
    return ok ? t113_check_action(msg, mask, used, slot) : 'C';
}

#endif
