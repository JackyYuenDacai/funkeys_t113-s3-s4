#define _GNU_SOURCE
#include "overlay.h"
#include <fcntl.h>
#include <linux/uinput.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

static int target(bool *legacy_key, bool *old_picoarch)
{
    static const char *const apps[] = {
        "/usr/games/picoarch", "/usr/games/gpsp", "/usr/games/sdlgnuboy",
        "/usr/games/fceux", "/usr/games/psnes", "/usr/games/pcsx",
        "/usr/games/PicoDrive", "/usr/games/mednafen", "/usr/bin/gmenu2x",
        "/usr/games/retrofe", "/usr/games/sdlretro",
        "/usr/games/drastic/drastic", "/usr/lib/miyoo64/ld-linux-armhf.so.3"
    };
    FILE *f = fopen("/run/funkey.pid", "r");
    if (!f) return -1;
    int pid;
    bool ok = fscanf(f, "%d", &pid) == 1 && pid > 1;
    fclose(f);
    if (!ok) return -1;
    char path[64], exe[256] = {0};
    snprintf(path, sizeof(path), "/proc/%d/exe", pid);
    if (readlink(path, exe, sizeof(exe)-1) < 0) return -1;
    /* An in-place system update can leave the previous PicoArch running. */
    bool old = !strcmp(exe, "/usr/games/picoarch (deleted)");
    if (old_picoarch) *old_picoarch = old;
    if (old) {
        *legacy_key = true;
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

/* The native menu is opt-in, for emulator-specific functions like saves. */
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
    bool legacy, old;
    char request[128];
    snprintf(request, sizeof(request), WB_RETURN_PATH, pid);
    if (target(&legacy, &old) != pid || !overlay_can_return(pid)) goto resume;
    int fd = open(request, O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC, 0600);
    if (fd < 0) goto resume;
    close(fd);
    /* SDL translates SIGTERM to SDL_QUIT. Allow normal save/cleanup and
     * never force-kill an emulator that doesn't acknowledge the request. */
    if (kill(pid, SIGTERM)) {
        unlink(request);
        goto resume;
    }
    overlay_resume(pid, false);
    for (int i = 0; i < 60; ++i) {
        usleep(50000);
        if (overlay_target(&legacy) != pid) return 0;
        /* Older PicoArch only handles SDL_QUIT in its native menu. */
        if (old && i == 14) overlay_resume(pid, true);
        if (old && i == 26) kill(pid, SIGTERM);
    }
    unlink(request);
    fprintf(stderr, "Emulator did not exit, leaving the session running\n");
    return -1;
resume:
    overlay_resume(pid, false);
    return -1;
}
