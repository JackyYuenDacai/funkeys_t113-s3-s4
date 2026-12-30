/* T113 private SDL2 only. The input thread recognizes a tap or chord.
 * The emulation thread owns the socket and the core's state callbacks. */
#ifndef T113_NDS_MENU_H
#define T113_NDS_MENU_H
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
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

static int panel_fd = -1;
static char panel_socket[108], panel_slots[108];
static pid_t panel_child;
static bool panel_down, panel_used, panel_requested;

/* Called before handle_hotkey consumes a chord. A tap opens on release,
 * so pressing Menu with A, the D-pad, L2 or R2 still works normally. */
static bool panel_hotkey(unsigned bits, bool select_modifier)
{
    const unsigned menu = 1u << KEY_BIT_MENU;
    const unsigned select = 1u << KEY_BIT_SELECT;
    const unsigned start = 1u << KEY_BIT_START;
    bool open = (bits & menu) && (bits & (start | select));
    if (select_modifier && bits == (select | start)) open = true;
    if (bits & menu) {
        panel_down = true;
        if (bits & ~menu) panel_used = true;
    } else {
        if (panel_down && !panel_used) open = true;
        panel_down = panel_used = false;
    }
    if (open) panel_requested = true;
    return open;
}

/* Match the indexed DraStic path, including libdtr's optional override.
 * A missing directory, malformed name or ambiguous file disables writes. */
static int panel_slot(unsigned slot)
{
    if (slot > 8 || !myhook.system) return -1;
    const char *name = myhook.system->gamecard_name;
    const char *root = myhook.system->user_root_path;
    bool custom = myconfig.state_path[0] != 0;
    if (custom) root = myconfig.state_path;
    if (!*name || !*root || !memchr(name, 0, sizeof(myhook.system->gamecard_name)) ||
        !memchr(root, 0, custom ? sizeof(myconfig.state_path) : sizeof(myhook.system->user_root_path)) ||
        strchr(name, '/')) return -1;
    char path[MAX_PATH];
    int n = snprintf(path, sizeof(path), "%s%s", root, custom ? "" : "/savestates");
    struct stat st;
    if (n < 0 || (size_t)n >= sizeof(path) || stat(path, &st) || !S_ISDIR(st.st_mode)) return -1;
    int rest = snprintf(path + n, sizeof(path) - n, "/%s_%u.dss", name, slot);
    if (rest < 0 || (size_t)rest >= sizeof(path) - n) return -1;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    return S_ISREG(st.st_mode) ? 1 : -1;
}

static void panel_publish(void)
{
    if (panel_fd < 0) return;
    char flags[9], tmp[sizeof(panel_slots) + 5];
    for (unsigned i = 0; i < sizeof(flags); i++) {
        int occupied = panel_slot(i);
        if (occupied < 0) {
            unlink(panel_slots);
            return;
        }
        flags[i] = '0' + occupied;
    }
    snprintf(tmp, sizeof(tmp), "%s.tmp", panel_slots);
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd >= 0) {
        bool ok = write(fd, flags, sizeof(flags)) == sizeof(flags);
        if (!close(fd) && ok && !rename(tmp, panel_slots)) return;
        unlink(tmp);
    }
    unlink(panel_slots);
}

static void panel_close(void)
{
    if (panel_fd < 0) return;
    close(panel_fd);
    panel_fd = -1;
    unlink(panel_socket);
    unlink(panel_slots);
}

static void panel_init(void)
{
    struct sockaddr_un addr = {.sun_family = AF_UNIX};
    snprintf(panel_socket, sizeof(panel_socket), T113_MENU_DIR "/t113-pico-%ld.sock", (long)getpid());
    snprintf(panel_slots, sizeof(panel_slots), T113_MENU_DIR "/t113-pico-%ld.slots", (long)getpid());
    strcpy(addr.sun_path, panel_socket);
    unlink(panel_socket);
    unlink(panel_slots);
    panel_fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (panel_fd < 0) return;
    mode_t mask = umask(0177);
    int ret = bind(panel_fd, (struct sockaddr *)&addr, sizeof(addr));
    umask(mask);
    if (ret) panel_close();
    else panel_publish();
}

static void panel_open(void)
{
    if (panel_child > 0) return;
    panel_publish();
    panel_child = fork();
    if (!panel_child) {
        /* The system menu uses musl. Keep the private glibc, SDL, ALSA
         * configuration and LD_PRELOAD hook inside DraStic. */
        char *argv[] = {"t113boy-startup", "--game-menu", NULL};
        char *env[] = {"HOME=/root", "PATH=/usr/bin:/bin:/usr/sbin:/sbin", NULL};
        execve(T113_STARTUP, argv, env);
        _exit(127);
    }
    if (panel_child < 0) perror("T113Boy game menu");
}

/* Never block the core waiting for a menu that may request SIGTERM. */
static bool panel_receive(unsigned char command[3])
{
    bool closed = false;
    if (panel_child > 0) {
        int status;
        pid_t done = waitpid(panel_child, &status, WNOHANG);
        if (done > 0 || (done < 0 && errno == ECHILD)) {
            panel_child = 0;
            closed = true;
            if (done > 0 && (!WIFEXITED(status) || WEXITSTATUS(status)))
                fprintf(stderr, "T113Boy game menu unavailable\n");
        }
    }
    if (panel_fd >= 0 && recv(panel_fd, command, 3, 0) == 2) {
        if ((command[0] == 'C' && !command[1]) ||
            ((command[0] == 'S' || command[0] == 'O' || command[0] == 'L') && command[1] <= 8))
            return true;
    }
    command[0] = 0;
    return closed;
}

static void panel_apply(unsigned char op, unsigned slot)
{
    if (op != 'S' && op != 'O' && op != 'L') return;
    if (!myvideo.state_busy && panel_slot(slot) == (op != 'S')) {
        if (op == 'L') load_state(slot);
        else save_state(slot);
    }
    panel_publish();
}
#endif
