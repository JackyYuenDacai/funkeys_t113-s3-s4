/* Build with src/shelf.c. Exercise both ephemeral and persistent sessions. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "../src/shelf.h"
#undef NDEBUG
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

static void test_limits(void)
{
    assert(!shelf_init(NULL));
    for (int i = 0; i < 64; i++) {
        char name[32];
        snprintf(name, sizeof(name), "Game %02d.gba", i);
        assert(!shelf_toggle("gba", name));
        assert(!shelf_recent("gba", name, "gpsp"));
    }
    assert(shelf_count(true) == 64 && shelf_count(false) == 12);
    assert(!strcmp(shelf_get(false, 11)->path, "Game 52.gba"));
    assert(!shelf_get(false, 12) && !shelf_get(true, -1));
    assert(shelf_toggle("gba", "New.gba") == -ENOSPC);
    assert(!shelf_toggle("gba", shelf_get(true, 36)->path));
    assert(!shelf_toggle("gba", "New.gba"));
    assert(!shelf_recent("gba", "Game 52.gba", "mgba"));
    assert(shelf_count(false) == 12);
    assert(!strcmp(shelf_get(false, 0)->emulator, "mgba"));
    assert(!strcmp(shelf_get(false, 1)->path, "Game 63.gba"));
    const char *bad[] = { "", ".", "..", "x/../y", "a/./b", "//network",
                         "/abs", "C:/absolute", "x\\y", "x\tg", "x\ny", "x/", "x//y" };
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i)
        assert(shelf_recent("gba", bad[i], "gpsp") == -EINVAL);
    assert(shelf_set_default("x/y", "foo") == -EINVAL);
    assert(shelf_set_default("gba", "foo;run") == -EINVAL);
    shelf_close();
}

int main(void)
{
    test_limits();
    char dir[64], file[96], missing[96];
#ifdef _WIN32
    snprintf(dir, sizeof(dir), "wb shelf-%u", (unsigned)_getpid());
    assert(!_mkdir(dir));
#else
    snprintf(dir, sizeof(dir), "wb shelf-%u", (unsigned)getpid());
    assert(!mkdir(dir, 0700));
#endif
    snprintf(file, sizeof(file), "%s/library.tsv", dir);
    snprintf(missing, sizeof(missing), "%s/missing", dir);
    assert(!shelf_init(missing));
    assert(shelf_toggle("gba", "X.gba") < 0 && !shelf_count(true));
    assert(!shelf_init(dir));
    const char *game = "A & B/Chris' 100% (\xe6\xb5\x8b\xe8\xaf\x95).gba";
    assert(!shelf_toggle("gba", game));
    assert(!shelf_set_default("gba", "core_gpsp"));
    assert(!shelf_recent("gba", game, "core_gpsp"));
    assert(!shelf_recent("nes", "Side scrolling.nes", "fceux"));
    shelf_close();

    FILE *f = fopen(file, "ab");
    assert(f);
    assert(fputs("F\tgba\t\t../danger.gba\nD\tgba\tbad;cmd\t\n", f) >= 0);
    for (int i = 0; i < 2000; i++) assert(fputc('x', f) == 'x');
    assert(fputs("F\tgba\t\ttoo-long.gba\nF\tgba\t\tLast.gba\r\n", f) >= 0);
    assert(fputs("F\tgba\t\tpartial.gba", f) >= 0);
    assert(!fclose(f));
    assert(!shelf_init(dir));
    assert(shelf_count(true) == 2 && shelf_count(false) == 2);
    assert(shelf_favorite("gba", game) && !shelf_favorite("nes", game));
    assert(shelf_favorite("gba", "Last.gba"));
    assert(!strcmp(shelf_get(false, 0)->system, "nes"));
    assert(!strcmp(shelf_get(false, 1)->path, game));
    assert(!strcmp(shelf_default("gba"), "core_gpsp"));
    assert(!shelf_set_default("gba", ""));
    assert(!shelf_toggle("gba", game));
    assert(!shelf_init(dir));
    assert(!shelf_favorite("gba", game) && !*shelf_default("gba"));
    shelf_close();
    assert(!remove(file));
#ifdef _WIN32
    assert(!_rmdir(dir));
#else
    assert(!rmdir(dir));
#endif
    puts("Shelf tests passed");
    return 0;
}
