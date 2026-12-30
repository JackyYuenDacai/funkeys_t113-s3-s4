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
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stop;
static void terminate(int signal_number)
{
    (void)signal_number;
    stop = 1;
}

static int game_pid(void)
{
    int pid;
    FILE *file = fopen("/run/funkey.pid", "r");
    if (!file) return -1;
    int parsed = fscanf(file, "%9d", &pid);
    fclose(file);
    if (parsed != 1 || pid <= 1) return -1;

    char path[64], exe[128], line[128];
    snprintf(path, sizeof(path), "/proc/%d/exe", pid);
    ssize_t len = readlink(path, exe, sizeof(exe)-1);
    if (len <= 0) return -1;
    exe[len] = 0;
    snprintf(path, sizeof(path), "/proc/%d/stat", pid);
    file = fopen(path, "r");
    if (!file) return -1;
    char *comm = fgets(line, sizeof(line), file) ? strrchr(line, ')') : NULL;
    fclose(file);
    /* The game is SIGSTOPped while the system overlay owns input. */
    return comm && comm[1] == ' ' && ds4_legacy_game(exe, comm[2]) ? pid : -1;
}

struct session {
    int pid, tty;
    unsigned vt;
    char fd_path[64];
};

/* SDL fbcon selects a spare VT and sets KD_GRAPHICS + K_MEDIUMRAW.
 * Require that exact active terminal to remain open by the same game. */
static bool active(const struct session *s)
{
    struct vt_stat vt;
    struct stat st;
    int mode, keyboard;
    return !stop && game_pid() == s->pid &&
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
    }
    closedir(dir);
    return found;
}

/* Probe just the main joystick interface. Opening unrelated evdev devices
 * on this kernel can block for a full RCU grace period on each close. */
static int open_pad(struct gamepad *pad)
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
            match = valid && ds4_legacy_id(bus, vendor, product, NULL);
            bluetooth = valid && bus == BUS_BLUETOOTH;
        }
        if (bluetooth && !strcmp(line, "N: Name=\"" DS4_LEGACY_BT_NAME "\"\n")) match = true;
        if (!match || strncmp(line, "H: Handlers=", 12) || !strstr(line, "js")) continue;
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
        if (!ioctl(fd, EVIOCGID, &id) && ds4_legacy_id(id.bustype, id.vendor, id.product, name) &&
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

static void bridge(const struct session *s, int input, int output, struct gamepad *pad)
{
    struct pollfd watch = {.fd = input, .events = POLLIN};
    unsigned held = 0;
    uint32_t last = milliseconds();
    while (!stop) {
        if (poll(&watch, 1, 50) < 0 || watch.revents & (POLLERR|POLLHUP|POLLNVAL)) break;
        /* Even a stationary DS4 streams reports. Poll ownership at most
         * every 50 ms while idle and always recheck before writing keys. */
        uint32_t now = milliseconds();
        if (now - last >= 50) {
            if (!active(s)) break;
            last = now;
        }
        if (!(watch.revents & POLLIN)) continue;
        struct input_event events[32];
        ssize_t n = read(input, events, sizeof(events));
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (n <= 0) break;
        for (size_t i = 0; i < (size_t)n / sizeof(*events); ++i) {
            pad_event(pad, &events[i]);
            if (events[i].type != EV_SYN ||
                (events[i].code != SYN_REPORT && events[i].code != SYN_DROPPED)) continue;
            unsigned next = pad_held(pad);
            if (next == held) continue;
            if (!active(s) || !send_keys(output, held, next)) goto done;
            held = next;
        }
    }
done:
    if (held && active(s)) send_keys(output, held, 0);
    /* Unregistering releases any remaining pressed keys even if the
     * output failed or the VT no longer belongs to this emulator. */
    ioctl(output, UI_DEV_DESTROY);
}

int main(void)
{
    struct sigaction action = {.sa_handler = terminate};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    while (!stop) {
        struct session s = {.pid = game_pid()};
        if (s.pid > 1) {
            struct gamepad pad;
            int input = open_pad(&pad);
            if (input >= 0) {
                if (find_vt(&s)) {
                    int output = make_keyboard();
                    if (output >= 0) {
                        /* Grab only the DS4, and only once the keyboard is
                         * ready. Native gamepad readers must not see both. */
                        if (active(&s) && !ioctl(input, EVIOCGRAB, 1)) {
                            bridge(&s, input, output, &pad);
                            ioctl(input, EVIOCGRAB, 0);
                        }
                        close(output);
                    }
                    close(s.tty);
                }
                close(input);
            }
        }
        if (!stop) poll(NULL, 0, 500);
    }
    return 0;
}
