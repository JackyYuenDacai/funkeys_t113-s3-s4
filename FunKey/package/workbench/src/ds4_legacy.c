/* A single-player compatibility bridge for the original FunKey SDL games.
 * Never generate a key from a paired pad merely because it is connected. */
#define _GNU_SOURCE
#include "ds4_legacy.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/kd.h>
#include <linux/uinput.h>
#include <linux/vt.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void terminate(int signal_number)
{
    (void)signal_number;
    stop = 1;
}

struct session {
    int pid, tty;
    unsigned vt;
    char fd_path[64], exe[128];
};

static int game_pid(char exe[128])
{
    int pid;
    FILE *file = fopen("/run/funkey.pid", "r");
    if (!file) return -1;
    int parsed = fscanf(file, "%9d", &pid);
    fclose(file);
    if (parsed != 1 || pid <= 1) return -1;

    char path[64], line[128];
    snprintf(path, sizeof(path), "/proc/%d/exe", pid);
    ssize_t len = readlink(path, exe, 128);
    if (len <= 0 || len >= 128) return -1;
    exe[len] = 0;
    snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    file = fopen(path, "r");
    if (!file) return -1;
    char *comm = fgets(line, sizeof(line), file) ? strrchr(line, ')') : NULL;
    fclose(file);
    /* The game is SIGSTOPped while the system overlay owns input. */
    return comm && comm[1] == ' ' && ds4_legacy_game(exe, comm[2]) ? pid : -1;
}

static bool running(const struct session *s)
{
    char exe[128];
    return !stop && game_pid(exe) == s->pid && !strcmp(s->exe, exe);
}

/* SDL fbcon selects a spare VT and sets KD_GRAPHICS + K_MEDIUMRAW.
 * Require that exact active terminal to remain open by the same game. */
static bool active(const struct session *s)
{
    struct vt_stat vt;
    struct stat st;
    int mode, keyboard;
    return running(s) &&
           !stat(s->fd_path, &st) && S_ISCHR(st.st_mode) &&
           st.st_rdev == makedev(4, s->vt) &&
           !ioctl(s->tty, VT_GETSTATE, &vt) && vt.v_active == s->vt &&
           !ioctl(s->tty, KDGETMODE, &mode) && mode == KD_GRAPHICS &&
           !ioctl(s->tty, KDGKBMODE, &keyboard) && keyboard == K_MEDIUMRAW;
}

static bool find_vt(struct session *s)
{
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d/fd", s->pid);
    DIR *dir = opendir(path);
    if (!dir) return false;
    bool found = false;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        struct stat st;
        if (fstatat(dirfd(dir), entry->d_name, &st, 0) || !S_ISCHR(st.st_mode) ||
            major(st.st_rdev) != 4) continue;
        s->vt = minor(st.st_rdev);
        if (!s->vt || s->vt >= 64) continue;
        snprintf(s->fd_path, sizeof(s->fd_path), "/proc/%d/fd/%.10s", s->pid, entry->d_name);
        snprintf(path, sizeof(path), "/dev/tty%u", s->vt);
        s->tty = open(path, O_RDONLY|O_NOCTTY|O_CLOEXEC|O_NONBLOCK);
        if (s->tty < 0) continue;
        if (active(s)) { found = true; break; }
        close(s->tty);
        s->tty = -1;
    }
    closedir(dir);
    return found;
}

/* Probe just the main joystick interface. Opening unrelated evdev devices
 * on this kernel can block for a full RCU grace period on each close. */
static bool pmhid(const char *name)
{
    return strstr(name, "PMHID") || strstr(name, "pmhid");
}

static int open_pad(struct gamepad *pad, bool onboard)
{
    FILE *file = fopen("/proc/bus/input/devices", "r");
    if (!file) return -1;
    char line[512];
    int fd = -1;
    bool match = false, bluetooth = false;
    while (fgets(line, sizeof(line), file)) {
        if (!strncmp(line, "I:", 2)) {
            unsigned bus, vendor, product;
            bool valid = sscanf(line, "I: Bus=%x Vendor=%x Product=%x",
                                &bus, &vendor, &product) == 3;
            match = !onboard && valid && ds4_legacy_id(bus, vendor, product, NULL);
            bluetooth = valid && bus == BUS_BLUETOOTH;
        }
        if (onboard && !strncmp(line, "N: Name=", 8)) match = pmhid(line);
        if (!onboard && bluetooth && !strcmp(line, "N: Name=\"" DS4_LEGACY_BT_NAME "\"\n")) match = true;
        if (!match || strncmp(line, "H: Handlers=", 12) || (!onboard && !strstr(line, "js"))) continue;
        const char *event = strstr(line, "event");
        unsigned index;
        if (!event || sscanf(event, "event%u", &index) != 1) continue;
        char path[48];
        snprintf(path, sizeof(path), "/dev/input/event%u", index);
        fd = open(path, O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
        if (fd < 0) continue;
        struct input_id id;
        char name[128] = {0};
        ioctl(fd, EVIOCGNAME(sizeof(name)-1), name);
        if (onboard && pmhid(name)) {
            *pad = (struct gamepad){0};
            break;
        }
        if (!onboard && !pmhid(name) && !ioctl(fd, EVIOCGID, &id) &&
            ds4_legacy_id(id.bustype, id.vendor, id.product, name) &&
            pad_probe(fd, pad)) break;
        close(fd);
        fd = -1;
    }
    fclose(file);
    return fd;
}

static int make_keyboard(void)
{
    int fd = open("/dev/uinput", O_WRONLY|O_CLOEXEC|O_NONBLOCK);
    if (fd < 0) return -1;
    struct uinput_user_dev dev = {.name = "T113Boy legacy keys", .id.bustype = BUS_VIRTUAL};
    if (ioctl(fd, UI_SET_EVBIT, EV_KEY)) goto fail;
    for (unsigned i = 0; i < PAD_COUNT; ++i)
        if (ioctl(fd, UI_SET_KEYBIT, ds4_legacy_keys[i])) goto fail;
    if (write(fd, &dev, sizeof(dev)) != sizeof(dev) || ioctl(fd, UI_DEV_CREATE)) goto fail;
    return fd;
fail:
    close(fd);
    return -1;
}

static bool send_keys(int fd, unsigned before, unsigned after)
{
    struct input_event out[PAD_COUNT+1];
    size_t bytes = ds4_legacy_changes(before, after, out) * sizeof(*out);
    return !bytes || write(fd, out, bytes) == (ssize_t)bytes;
}

static uint32_t milliseconds(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint32_t)now.tv_sec * 1000u + now.tv_nsec / 1000000;
}

/* A gesture can ask a cooperating game to open its panel. The caller
 * must still own the live game, before it pauses or takes the menu lock. */
static int request_menu(const char *pid)
{
    struct session s = {.tty = -1};
    s.pid = game_pid(s.exe);
    char expected[16];
    snprintf(expected, sizeof(expected), "%d", s.pid);
    if (s.pid <= 1 || strcmp(pid, expected) || !legacy_menu_installed(s.exe) || !find_vt(&s))
        return 1;
    int output = make_keyboard();
    bool sent = false;
    if (output >= 0) {
        usleep(60000);
        unsigned menu = 1u << PAD_MENU;
        sent = active(&s) && legacy_menu_installed(s.exe) && send_keys(output, 0, menu);
        if (sent) {
            usleep(100000);
            if (active(&s)) send_keys(output, menu, 0);
        }
        /* Unregistering also releases Q if the game is already paused. */
        ioctl(output, UI_DEV_DESTROY);
        close(output);
    }
    close(s.tty);
    return sent ? 0 : 1;
}

/* Unpatched games get the common panel directly. Drop all grabs first,
 * and let Startup revalidate the same PID before stopping the game. */
static void game_menu(const struct session *s)
{
    if (!running(s)) return;
    pid_t child = fork();
    if (!child) {
        char pid[48];
        snprintf(pid, sizeof(pid), "T113_GAME_PID=%d", s->pid);
        char *argv[] = {"t113boy-startup", "--game-menu", NULL};
        char *env[] = {"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",
                       "HOME=/mnt/FunKey", pid, NULL};
        if (running(s)) execve("/usr/bin/t113boy-startup", argv, env);
        _exit(127);
    }
    if (child > 0)
        while (waitpid(child, NULL, 0) < 0 && errno == EINTR && !stop) {}
}

static void bridge(struct session *s)
{
    enum { DS4, ONBOARD, SOURCES };
    struct pollfd watch[SOURCES] = {{.fd = -1, .events = POLLIN}, {.fd = -1, .events = POLLIN}};
    struct gamepad pads[SOURCES] = {0};
    bool keyboard = strcmp(s->exe, "/usr/games/sdlretro") != 0;
    bool grabbed = false, overlay = false;
    int output = -1;
    unsigned held = 0;
    uint32_t last = milliseconds(), scan = last - 500u;
    while (!stop) {
        uint32_t now = milliseconds();
        if (now - scan >= 500) {
            scan = now;
            for (int i = 0; i < SOURCES; ++i)
                if (watch[i].fd < 0) watch[i].fd = open_pad(&pads[i], i == ONBOARD);
            if (keyboard && output < 0 && (watch[DS4].fd >= 0 || legacy_menu_installed(s->exe)) &&
                find_vt(s)) {
                output = make_keyboard();
                if (output < 0) {
                    close(s->tty);
                    s->tty = -1;
                }
            }
            /* The built-in buttons and SDLRetro are always passive. */
            if (output >= 0 && watch[DS4].fd >= 0 && !grabbed && active(s))
                grabbed = !ioctl(watch[DS4].fd, EVIOCGRAB, 1);
        }
        if (poll(watch, SOURCES, 50) < 0) break;
        /* Even a stationary DS4 streams reports. Poll ownership at most
         * every 50 ms while idle and always recheck before writing keys. */
        now = milliseconds();
        if (now - last >= 50) {
            if (!(output >= 0 ? active(s) : running(s))) break;
            last = now;
        }
        for (int i = 0; i < SOURCES; ++i) {
            if (watch[i].revents & (POLLERR|POLLHUP|POLLNVAL)) goto done;
            if (!(watch[i].revents & POLLIN)) continue;
            struct input_event events[32];
            ssize_t n = read(watch[i].fd, events, sizeof(events));
            if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
            if (n <= 0) goto done;
            for (size_t j = 0; j < (size_t)n / sizeof(*events); ++j) {
                pad_event(&pads[i], &events[j]);
                if (events[j].type != EV_SYN ||
                    (events[j].code != SYN_REPORT && events[j].code != SYN_DROPPED)) continue;
                unsigned pad = pad_held(&pads[DS4]), onboard = pad_held(&pads[ONBOARD]);
                bool menu = (pad | onboard) & (1u << PAD_MENU);
                bool hooked = menu && output >= 0 && legacy_menu_installed(s->exe);
                unsigned next;
                overlay = ds4_legacy_route(pad, onboard, grabbed, hooked, &next);
                if (overlay) goto done;
                if (next == held) continue;
                if (!active(s) || !send_keys(output, held, next)) goto done;
                held = next;
            }
        }
    }
done:
    if (held && active(s)) send_keys(output, held, 0);
    if (grabbed) ioctl(watch[DS4].fd, EVIOCGRAB, 0);
    if (output >= 0) {
        ioctl(output, UI_DEV_DESTROY);
        close(output);
    }
    if (s->tty >= 0) close(s->tty);
    for (int i = 0; i < SOURCES; ++i)
        if (watch[i].fd >= 0) close(watch[i].fd);
    if (overlay) game_menu(s);
}

int main(int argc, char **argv)
{
    struct sigaction action = {.sa_handler = terminate};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    if (argc == 3 && !strcmp(argv[1], "--menu")) return request_menu(argv[2]);
    if (argc != 1) return 1;
    while (!stop) {
        struct session s = {.tty = -1};
        s.pid = game_pid(s.exe);
        if (s.pid > 1) bridge(&s);
        if (!stop) poll(NULL, 0, 500);
    }
    return 0;
}
