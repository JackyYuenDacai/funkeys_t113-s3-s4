/* Launch one installed emulator, handing the controller and framebuffer to
 * the child until it exits. Never interpret the ROM name as a command. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "games.h"
#include "overlay.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define GAME_HOME_DIR "/mnt/FunKey"
#define PID_TOOL "/usr/local/sbin/pid"

static int failure(char *error, size_t size, int code, const char *label)
{
    if (error && size)
        snprintf(error, size, "%s: %s", label, strerror(code));
    return -code;
}

/* Re-resolve saved IDs against the current catalog and filesystem. A card
 * swap or stale favorite cannot introduce a new program or flags. */
static int resolve_game(const char *rom, const char *id, struct wb_emulator *out)
{
    char path[PATH_MAX];
    struct stat st;
    if (!id || !rom || rom[0] != '/') return -EINVAL;
    if (!realpath(rom, path) || stat(path, &st) || access(path, R_OK)) return -errno;
    if (strcmp(path, rom) || !S_ISREG(st.st_mode)) return -EINVAL;

    const char *filename = strrchr(path, '/') + 1;
    for (int i = 0; i < wb_system_count; ++i) {
        const char *root = wb_systems[i].dir;
        size_t len = strlen(root);
        if (strncmp(root, path, len) || path[len] != '/' || !wb_rom_matches(i, filename))
            continue;
        struct wb_emulator choices[WB_EMU_MAX];
        int count = wb_emulators(i, filename, NULL, choices, WB_EMU_MAX);
        for (int j = 0; j < count; ++j) {
            if (strcmp(id, choices[j].id)) continue;
            if (!choices[j].available) return -ENOENT;
            *out = choices[j];
            return 0;
        }
    }
    return -EINVAL;
}

/* Match lynx_launch.sh without replacing an existing user BIOS. */
static int lynx_bios(void)
{
    const char *dir = GAME_HOME_DIR "/.picoarch/system";
    const char *bios = GAME_HOME_DIR "/.picoarch/system/lynxboot.img";
    if (access(bios, R_OK) == 0) return 0;
    if (mkdir(GAME_HOME_DIR "/.picoarch", 0755) && errno != EEXIST) return -errno;
    if (mkdir(dir, 0755) && errno != EEXIST) return -errno;
    int src = open("/usr/games/lynxboot.img", O_RDONLY | O_CLOEXEC);
    if (src < 0) return -errno;
    int dst = open(bios, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
    int rc = dst < 0 ? -errno : 0;
    while (!rc) {
        char buf[4096];
        ssize_t n = read(src, buf, sizeof(buf));
        if (!n) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            rc = -errno;
            break;
        }
        for (ssize_t off = 0; off < n;) {
            ssize_t nw = write(dst, buf + off, n - off);
            if (nw < 0 && errno == EINTR) continue;
            if (nw <= 0) {
                rc = nw ? -errno : -EIO;
                break;
            }
            off += nw;
        }
    }
    close(src);
    if (dst >= 0) {
        if (close(dst) && !rc) rc = -errno;
        if (rc) unlink(bios);
    }
    return rc;
}

static int wait_child(pid_t child, int *status)
{
    int rc;
    do rc = waitpid(child, status, 0); while (rc < 0 && errno == EINTR);
    return rc < 0 ? -errno : 0;
}

static void helper(const char *path, const char *action, const char *arg)
{
    if (access(path, X_OK)) return;
    pid_t child = fork();
    if (!child) {
        execl(path, path, action, arg, (char *)NULL);
        _exit(127);
    }
    int status;
    if (child < 0 || wait_child(child, &status) || !WIFEXITED(status) || WEXITSTATUS(status))
        fprintf(stderr, "workbench: %s failed\n", path);
}

#define ARG_COUNT (sizeof(((struct wb_emulator *)0)->args) / sizeof(const char *))
static void arguments(const struct wb_emulator *emu, const char *rom, char **argv)
{
    *argv++ = (char *)emu->exe;
    if (emu->core) *argv++ = (char *)emu->core;
    for (size_t i = 0; i < ARG_COUNT && emu->args[i]; ++i)
        *argv++ = (char *)emu->args[i];
    *argv++ = (char *)rom;
    *argv = NULL;
}

int wb_play(const struct wb_emulator *emu, const char *rom, char *error, size_t size)
{
    if (error && size) error[0] = 0;
    struct stat st;
    if (!lstat("/mnt/instant_play", &st))
        return failure(error, size, EBUSY, "Resume Instant Play first");
    if (errno != ENOENT) return failure(error, size, errno, "Instant Play");
    if (access("/run/rebooting", F_OK) == 0)
        return failure(error, size, EBUSY, "Shutting down");
    struct wb_emulator chosen;
    int rc = resolve_game(rom, emu ? emu->id : NULL, &chosen);
    if (rc) return failure(error, size, -rc, "ROM or emulator");
    if (chosen.core && !strcmp(chosen.id, "lr-mednafen_lynx")) {
        rc = lynx_bios();
        if (rc) return failure(error, size, -rc, "Lynx BIOS");
    }

    int checkpoint = emu->checkpoint;
    if (checkpoint && (!chosen.core || checkpoint < -1 || checkpoint > 100))
        return failure(error, size, EINVAL, "Invalid checkpoint");
    char *argv[ARG_COUNT + 4];
    arguments(&chosen, rom, argv);
    /* A successful exec closes the writer. Only then can pid record
     * resolve /proc/<child>/exe for Instant Play's saved binary path. */
    int pipefd[2];
    if (pipe2(pipefd, O_CLOEXEC)) return failure(error, size, errno, "Launch pipe");
    pid_t child = fork();
    if (!child) {
        close(pipefd[0]);
        char slot[16];
        snprintf(slot, sizeof(slot), "%d", checkpoint - 1);
        if (!chdir(GAME_HOME_DIR) &&
            !setenv("T113BOY_LAUNCH_FRAME", "1", 1) &&
            (!chosen.core || !setenv("HOME", GAME_HOME_DIR, 1)) &&
            (checkpoint ? !setenv("PICOARCH_START_SLOT", checkpoint < 0 ? "new" : slot, 1)
                        : !unsetenv("PICOARCH_START_SLOT")))
            execv(argv[0], argv);
        int err = errno;
        while (write(pipefd[1], &err, sizeof(err)) < 0 && errno == EINTR) {}
        _exit(127);
    }
    int err = errno;
    close(pipefd[1]);
    if (child < 0) {
        close(pipefd[0]);
        return failure(error, size, err, "Launch");
    }
    ssize_t n;
    do n = read(pipefd[0], &err, sizeof(err)); while (n < 0 && errno == EINTR);
    if (n < 0) err = errno;
    close(pipefd[0]);
    int status;
    if (n != 0) {
        wait_child(child, &status);
        return failure(error, size, err, "Start emulator");
    }
    char pid[24];
    snprintf(pid, sizeof(pid), "%ld", (long)child);
    /* Scope a confirmed return to this launch, even after PID reuse. */
    char request[128];
    snprintf(request, sizeof(request), WB_RETURN_PATH, (int)child);
    unlink(request);
    helper(PID_TOOL, "record", pid);
    rc = wait_child(child, &status);
    bool home = unlink(request) == 0;
    helper(PID_TOOL, "erase", NULL);
    helper("/usr/local/sbin/termfix_all", NULL, NULL);
    helper("/usr/local/sbin/keymap", "default", NULL);
    if (rc) return failure(error, size, -rc, "Wait for emulator");
    if (home && (WIFEXITED(status) || (WIFSIGNALED(status) && WTERMSIG(status) == SIGTERM)))
        return WB_PLAY_HOME;
    if (!strcmp(chosen.id, "miyoo64") && WIFEXITED(status) &&
        (WEXITSTATUS(status) == 43 || WEXITSTATUS(status) == 44)) {
        if (error && size)
            snprintf(error, size, "%s", WEXITSTATUS(status) == 43 ?
                     "Unsupported Miyoo64 game or ROM version" : "Check Miyoo64 files and storage");
        return -EIO;
    }
    if (checkpoint && WIFEXITED(status) && WEXITSTATUS(status) == 42)
        return failure(error, size, EINVAL, "Could not load checkpoint");
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        if (error && size)
            snprintf(error, size, WIFEXITED(status) ? "Emulator exit %d" : "Emulator signal %d",
                     WIFEXITED(status) ? WEXITSTATUS(status) : WTERMSIG(status));
        return -EIO;
    }
    return 0;
}
