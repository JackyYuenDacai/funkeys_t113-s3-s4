#define _GNU_SOURCE
#include "overlay.h"
#include <fcntl.h>
#include <linux/uinput.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#ifndef WB_PICO_PATH
#define WB_PICO_PATH "/run/t113-pico-%d"
#endif

static int target(bool *legacy_key, bool *pico)
{
    static const char *const apps[] = {
        "/usr/games/gpsp", "/usr/games/sdlgnuboy",
        "/usr/games/fceux", "/usr/games/psnes", "/usr/games/pcsx",
        "/usr/games/PicoDrive", "/usr/games/mednafen", "/usr/bin/gmenu2x",
        "/usr/games/retrofe", "/usr/games/sdlretro",
        "/usr/games/drastic/drastic", "/usr/lib/miyoo64/ld-linux-armhf.so.3"
    };
    char path[64], exe[256] = {0};
    /* Physical Menu comes from PicoArch itself, including standalone
     * launches without a PID file. Gestures still use the recorded PID. */
    int pid = getppid();
    snprintf(path, sizeof(path), "/proc/%d/exe", pid);
    bool direct = pid > 1 && readlink(path, exe, sizeof(exe)-1) > 0 &&
        (!strcmp(exe, "/usr/games/picoarch") || !strcmp(exe, "/usr/games/picoarch (deleted)"));
    if (!direct) {
        FILE *f = fopen("/run/funkey.pid", "r");
        if (!f) return -1;
        bool ok = fscanf(f, "%d", &pid) == 1 && pid > 1;
        fclose(f);
        if (!ok) return -1;
        memset(exe, 0, sizeof exe);
        snprintf(path, sizeof(path), "/proc/%d/exe", pid);
        if (readlink(path, exe, sizeof(exe)-1) < 0) return -1;
    }
    /* An in-place system update can leave the previous PicoArch running. */
    bool old = !strcmp(exe, "/usr/games/picoarch (deleted)");
    bool is_pico = old || !strcmp(exe, "/usr/games/picoarch");
    if (pico) *pico = is_pico;
    if (is_pico) {
        *legacy_key = false;
        return pid;
    }
    for (size_t i = 0; i < sizeof(apps)/sizeof(*apps); ++i) {
        if (strcmp(exe, apps[i])) continue;
        *legacy_key = !strstr(exe, "/drastic/") && !strstr(exe, "/sdlretro") &&
                      !strstr(exe, "/miyoo64/");
        return pid;
    }
    return -1;
}

int overlay_target(bool *legacy_key)
{
    return target(legacy_key, NULL);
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

int overlay_pause(int pid)
{
    char state = process_state(pid, NULL);
    if ((state != 'R' && state != 'S') || kill(pid, SIGSTOP)) return -1;
    for (int i = 0; i < 50; ++i) {
        if (process_state(pid, NULL) == 'T') return 0;
        usleep(5000);
    }
    kill(pid, SIGCONT);
    return -1;
}

/* A classic frontend or a standalone emulator has no startup waiting
 * for it. A running launcher may have been updated while the game ran. */
bool overlay_can_return(int pid)
{
    int parent = 0;
    if (process_state(pid, &parent) != 'T' || parent <= 1) return false;
    char path[64], exe[256] = {0};
    snprintf(path, sizeof(path), "/proc/%d/exe", parent);
    if (readlink(path, exe, sizeof(exe)-1) < 0) return false;
    return !strcmp(exe, "/usr/bin/funkey-workbench") ||
           !strcmp(exe, "/usr/bin/funkey-workbench (deleted)");
}

/* Only a cooperating PicoArch process receives slot and reset requests.
 * The child menu cannot supply a pathname or an arbitrary command. */
static int pico_slots(int pid)
{
    char path[128], flags[11];
    snprintf(path, sizeof path, WB_PICO_PATH ".slots", pid);
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    struct stat st;
    ssize_t n = fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() ?
                -1 : read(fd, flags, sizeof flags);
    close(fd);
    if (n != 9 && !(n == 10 && flags[9] == '\n')) return -1;
    int mask = 0;
    for (int i = 0; i < 9; ++i) {
        if (flags[i] == '1') mask |= 1 << i;
        else if (flags[i] != '0') return -1;
    }
    return mask;
}

static bool pico_endpoint(int pid, struct sockaddr_un *addr)
{
    if (pid <= 1) return false;
    *addr = (struct sockaddr_un){.sun_family = AF_UNIX};
    snprintf(addr->sun_path, sizeof addr->sun_path, WB_PICO_PATH ".sock", pid);
    struct stat st;
    return !lstat(addr->sun_path, &st) && S_ISSOCK(st.st_mode) &&
           st.st_uid == geteuid() && !(st.st_mode & 0077);
}

bool overlay_pico(int pid, int *slots)
{
    bool legacy, pico;
    struct sockaddr_un addr;
    if (target(&legacy, &pico) != pid || !pico || !pico_endpoint(pid, &addr)) return false;
    *slots = pico_slots(pid);
    return true;
}

static bool pico_send(int pid, int action)
{
    unsigned char msg[2] = {'C', 0};
    if (action == 30) msg[0] = 'R';
    else if (action != 0) {
        if (action < 10 || action > 28 || action == 19) return false;
        int mask = pico_slots(pid);
        msg[0] = action < 20 ? 'S' : 'L';
        msg[1] = action % 10;
        if (mask < 0 || (msg[0] == 'L' && !(mask & (1 << msg[1])))) return false;
        if (msg[0] == 'S' && (mask & (1 << msg[1]))) msg[0] = 'O';
    }
    struct sockaddr_un addr;
    if (!pico_endpoint(pid, &addr)) return false;
    int fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return false;
    ssize_t sent = sendto(fd, msg, sizeof msg, 0, (struct sockaddr *)&addr, sizeof addr);
    close(fd);
    return sent == sizeof msg;
}

bool overlay_pico_command(int pid, int action, int shown_slots)
{
    bool legacy, pico;
    if (target(&legacy, &pico) != pid || !pico || process_state(pid, NULL) != 'T') return false;
    if (action >= 10 && action <= 28 && shown_slots != pico_slots(pid)) return false;
    return pico_send(pid, action);
}

/* Legacy emulators can still opt into an emulator-specific menu. */
void overlay_resume(int pid, bool native)
{
    bool legacy = false;
    if (kill(pid, SIGCONT) || !native || overlay_target(&legacy) != pid || !legacy) return;
    int fd = open("/dev/uinput", O_WRONLY|O_NONBLOCK|O_CLOEXEC);
    if (fd < 0) return;
    struct uinput_user_dev dev = {.name="T113Boy Menu", .id.bustype=BUS_VIRTUAL};
    if (!ioctl(fd, UI_SET_EVBIT, EV_KEY) && !ioctl(fd, UI_SET_KEYBIT, KEY_Q) &&
        write(fd, &dev, sizeof(dev)) == sizeof(dev) && !ioctl(fd, UI_DEV_CREATE)) {
        struct input_event key[] = {{.type=EV_KEY,.code=KEY_Q,.value=1},
                                    {.type=EV_SYN,.code=SYN_REPORT}};
        usleep(60000);
        if (write(fd, key, sizeof(key)) == sizeof(key)) {
            usleep(100000);
            key[0].value = 0;
            write(fd, key, sizeof(key));
        }
        ioctl(fd, UI_DEV_DESTROY);
    }
    close(fd);
}

int overlay_return(int pid)
{
    bool legacy, pico;
    char request[128];
    snprintf(request, sizeof(request), WB_RETURN_PATH, pid);
    if (target(&legacy, &pico) != pid || process_state(pid, NULL) != 'T') goto resume;
    bool home = overlay_can_return(pid);
    if (home) {
        int fd = open(request, O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC, 0600);
        if (fd < 0) goto resume;
        close(fd);
    } else if (!pico) goto resume;
    /* SDL translates SIGTERM to SDL_QUIT. Allow normal save/cleanup and
     * never force-kill an emulator that doesn't acknowledge the request. */
    if (kill(pid, SIGTERM)) {
        if (home) unlink(request);
        goto resume;
    }
    overlay_resume(pid, false);
    for (int i = 0; i < 60; ++i) {
        usleep(50000);
        if (overlay_target(&legacy) != pid) return 0;
    }
    if (home) unlink(request);
    fprintf(stderr, "Emulator did not exit, leaving the session running\n");
    return -1;
resume:
    overlay_resume(pid, false);
    return -1;
}
