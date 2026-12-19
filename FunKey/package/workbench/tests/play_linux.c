/* Linux only. The catalog, ROM, startup state and emulator are fixtures.
 * The real parent/child exec handshake and wait status paths are used. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../src/games.h"

static char root[] = "/tmp/wb-rom-XXXXXX";
static bool pending, missing, fail_exec;
#define LEAF "test's game $(sample); (USA).cue"
const struct wb_system wb_systems[] = {{"ps1", "PlayStation", root}};
const int wb_system_count = 1;

bool wb_rom_matches(int system, const char *filename)
{
    return system == 0 && !strcmp(filename, LEAF);
}

int wb_emulators(int sys, const char *name, const char *prefix,
                 struct wb_emulator *out, int cap)
{
    assert(!prefix && cap > 1 && wb_rom_matches(sys, name));
    out[0] = (struct wb_emulator){"pcsx", "PCSX", "/usr/games/pcsx", NULL,
                                 {"-frameskip", "-cdfile"}, !missing, 0};
    out[1] = (struct wb_emulator){"lr", "PicoArch", "/usr/games/picoarch",
                                 "/mnt/Libretro/cores/pcsx_rearmed_libretro.so", {NULL}, true, 0};
    return 2;
}

/* Keep the tests isolated even if run on a FunKey installation. */
static int test_lstat(const char *path, struct stat *st)
{
    (void)st;
    assert(!strcmp(path, "/mnt/instant_play"));
    errno = ENOENT;
    return pending ? 0 : -1;
}
static int test_access(const char *path, int mode)
{
    if (mode == R_OK) return access(path, mode);
    errno = ENOENT;
    return -1;
}
static int test_exec(const char *exe, char *const argv[])
{
    assert(!strcmp(exe, argv[0]));
    if (fail_exec) {
        errno = ENOEXEC;
        return -1;
    }
    return execv("/proc/self/exe", argv);
}
#define lstat test_lstat
#define access test_access
#define chdir(path) chdir(root)
#define execv test_exec
#define WB_RETURN_PATH "/tmp/wb-test-home-%d"
#include "../src/play_linux.c"

int main(int argc, char **argv)
{
    if (argc > 1) {
        assert(strstr(argv[argc - 1], "/nested/" LEAF));
        if (!strcmp(argv[0], "/usr/games/pcsx")) {
            assert(argc == 4 && !strcmp(argv[1], "-frameskip") && !strcmp(argv[2], "-cdfile"));
            if (getenv("WB_TEST_RETURN")) {
                char request[128];
                snprintf(request, sizeof(request), WB_RETURN_PATH, (int)getpid());
                int fd = open(request, O_WRONLY|O_CREAT|O_EXCL, 0600);
                assert(fd >= 0 && !close(fd));
                if (getenv("WB_TEST_SIGNAL")) raise(SIGTERM);
            }
            return 0;
        }
        assert(argc == 3 && !strcmp(argv[0], "/usr/games/picoarch"));
        assert(!strcmp(argv[1], "/mnt/Libretro/cores/pcsx_rearmed_libretro.so"));
        if (getenv("EXPECT_SLOT")) {
            assert(getenv("PICOARCH_START_SLOT"));
            assert(!strcmp(getenv("PICOARCH_START_SLOT"), getenv("EXPECT_SLOT")));
        } else assert(!getenv("PICOARCH_START_SLOT"));
        return 17;
    }
    char dir[128], path[256], alias[256], error[80];
    assert(mkdtemp(root));
    snprintf(dir, sizeof(dir), "%s/nested", root);
    assert(!mkdir(dir, 0700));
    snprintf(path, sizeof(path), "%s/" LEAF, dir);
    FILE *rom = fopen(path, "wb");
    assert(rom && !fclose(rom));
    struct wb_emulator supplied = {.id = "pcsx", .exe = "/ignored", .args = {"ignored"}};
    pending = true;
    assert(wb_play(&supplied, path, error, sizeof(error)) == -EBUSY);
    pending = false;
    assert(wb_play(&supplied, path, error, sizeof(error)) == 0 && !*error);
    assert(!setenv("WB_TEST_RETURN", "1", 1));
    assert(wb_play(&supplied, path, error, sizeof(error)) == WB_PLAY_HOME && !*error);
    assert(!setenv("WB_TEST_SIGNAL", "1", 1));
    assert(wb_play(&supplied, path, error, sizeof(error)) == WB_PLAY_HOME && !*error);
    unsetenv("WB_TEST_RETURN");
    unsetenv("WB_TEST_SIGNAL");
    supplied.id = "lr";
    assert(wb_play(&supplied, path, error, sizeof(error)) == -EIO && strstr(error, "17"));
    for (int i = 0; i < 3; i++) {
        supplied.checkpoint = (int[]){100, 1, -1}[i];
        assert(!setenv("EXPECT_SLOT", ((const char *[]){"99", "0", "new"})[i], 1));
        assert(wb_play(&supplied, path, error, sizeof(error)) == -EIO && strstr(error, "17"));
    }
    unsetenv("EXPECT_SLOT");
    supplied.checkpoint = 101;
    assert(wb_play(&supplied, path, error, sizeof(error)) == -EINVAL);
    supplied.checkpoint = 0;
    supplied.id = "unknown";
    assert(wb_play(&supplied, path, error, sizeof(error)) == -EINVAL);
    supplied.id = "pcsx";
    missing = true;
    assert(wb_play(&supplied, path, error, sizeof(error)) == -ENOENT);
    missing = false;
    fail_exec = true;
    assert(wb_play(&supplied, path, error, sizeof(error)) == -ENOEXEC);
    snprintf(alias, sizeof(alias), "%s/" LEAF, root);
    assert(!symlink(path, alias));
    assert(wb_play(&supplied, alias, error, sizeof(error)) == -EINVAL);
    assert(!unlink(alias) && !unlink(path) && !rmdir(dir) && !rmdir(root));
    puts("ROM launch checks passed");
    return 0;
}
