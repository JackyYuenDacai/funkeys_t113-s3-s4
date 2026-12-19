/* Exercise the real filesystem in an isolated, newly-created directory. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#undef NDEBUG
#include "rom_scan.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#define mkdir_test(name) _mkdir(name)
#define rmdir_test(name) _rmdir(name)
static wchar_t prev[32768], root[32768];

static void start(void)
{
    wchar_t tmp[32768];
    DWORD len = GetCurrentDirectoryW(32768, prev);
    assert(len && len < 32768);
    len = GetTempPathW(32768, tmp);
    assert(len && len < 32700);
    assert(swprintf(root, 32768, L"%lswb-scan-%lu-%lu", tmp,
                    GetCurrentProcessId(), GetTickCount()) > 0);
    assert(CreateDirectoryW(root, NULL) && SetCurrentDirectoryW(root));
}

static void fixture(const char *name, bool create)
{
    wchar_t file[256];
    assert(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1, file, 256));
    if (create) {
        FILE *f = _wfopen(file, L"wb");
        assert(f && !fclose(f));
    } else {
        assert(!_wremove(file));
    }
}

static void finish(void)
{
    assert(SetCurrentDirectoryW(prev) && RemoveDirectoryW(root));
}
#else
#include <sys/stat.h>
#include <unistd.h>
#define mkdir_test(name) mkdir(name, 0700)
#define rmdir_test(name) rmdir(name)
static char root[] = "/tmp/wb-scan-XXXXXX";

static void start(void)
{
    assert(mkdtemp(root) && !chdir(root));
}

static void fixture(const char *name, bool create)
{
    if (create) {
        FILE *f = fopen(name, "wb");
        assert(f && !fclose(f));
    } else {
        assert(!unlink(name));
    }
}

static void finish(void)
{
    assert(!chdir("/") && !rmdir(root));
}
#endif

static bool accepted(int system, const char *name)
{
    assert(system == 7 && !strchr(name, '/'));
    const char *ext = strrchr(name, '.');
    return ext && (!strcmp(ext, ".gba") || !strcmp(ext, ".GBA"));
}

int main(void)
{
    start();
    const char *dirs[] = {"Summer", "Summer/Round 1", "Fall", "media", "BIOS", ".hidden", "cores"};
    const char *files[] = {
        "first.GBA", "Fall/alpha.gba", "Summer/Round 1/Alpha.gba", "Summer/Bob's Game.gba",
        "media/Box.gba", "BIOS/cpu.gba", ".hidden/private.gba", "cores/skip.gba",
        ".DS_Store.gba", "test.gba.png", "\xe6\xb8\xb8\xe6\x88\x8f.gba"
    };
    struct rom_list list = {0};
    assert(rom_scan(&list, "absent", 7, accepted) == -ENOENT);
    assert(!rom_scan(&list, ".", 7, accepted) && !list.count && !list.truncated);
    size_t ndirs = sizeof(dirs) / sizeof(dirs[0]);
    for (size_t i = 0; i < ndirs; i++) assert(!mkdir_test(dirs[i]));
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) fixture(files[i], true);
#ifndef _WIN32
    assert(!symlink("first.GBA", "alias.gba") && !symlink(".", "loop"));
    assert(rom_scan(&list, "loop", 7, accepted) < 0);
#endif
    assert(!rom_scan(&list, ".", 7, accepted));
    assert(list.count == 5 && !list.truncated);
    const int expected[] = {1, 2, 3, 0, 10};
    for (size_t i = 0; i < list.count; i++) assert(!strcmp(list.paths[i], files[expected[i]]));
    char deep[64] = "";
    for (int i = 0; i < 17; i++) {
        strcat(deep, i ? "/d" : "d");
        assert(!mkdir_test(deep));
    }
    assert(!rom_scan(&list, ".", 7, accepted) && list.truncated && list.count == 5);
    assert(!rom_scan(&list, "Summer", 7, accepted) && list.count == 2 && !list.truncated);
    assert(!strcmp(list.paths[0], "Round 1/Alpha.gba"));
    rom_free(&list);
    assert(!list.paths && !list.count && !list.truncated);
    while (deep[0]) {
        assert(!rmdir_test(deep));
        size_t len = strlen(deep);
        deep[len == 1 ? 0 : len - 2] = 0;
    }
#ifndef _WIN32
    assert(!unlink("alias.gba") && !unlink("loop"));
#endif
    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) fixture(files[i], false);
    while (ndirs) assert(!rmdir_test(dirs[--ndirs]));
    finish();
    puts("ROM scanner checks passed");
    return 0;
}
