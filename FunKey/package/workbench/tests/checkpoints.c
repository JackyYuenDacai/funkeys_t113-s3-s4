#define _GNU_SOURCE
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include "games.h"
#include "shelf.h"

#define BASE "mock-sd/mnt/FunKey/.picoarch/data/fbalpha2012"
#define TITLE "NEO GEO/mslug2.zip"
static int expected;
const char *wb_library_directory(void) { return NULL; }
int wb_play(const struct wb_emulator *e, const char *rom, char *error, size_t size)
{
    (void)error; (void)size;
    assert(!strcmp(rom, "mock-sd/mnt/Libretro/" TITLE));
    assert(!strcmp(e->id, "lr-fbalpha2012"));
    assert(e->checkpoint == expected);
    return 0;
}

static void choose(int slot, int row)
{
    games_enter();
    assert(!shelf_recent("arcade", TITLE, "lr-fbalpha2012"));
    games_open_recent();
    games_key(WB_A);
    struct view v = {0};
    games_view(&v);
    assert(!strcmp(v.lines[0], "Continue"));
    assert(!strcmp(v.lines[1], "Browse saves"));
    assert(!strcmp(v.lines[2], "Start new game"));
    games_tap(row);
    if (row == 1) {
        memset(&v, 0, sizeof(v));
        games_view(&v);
        assert(!strcmp(v.lines[0], "Auto checkpoint"));
        assert(!strcmp(v.lines[1], "Save slot 3"));
        assert(!*v.lines[2]);
        games_key(WB_DOWN);
        games_key(WB_A);
    }
    expected = slot;
    assert(games_pending());
    games_view(&v);
    assert(v.loading && !strcmp(v.lines[0], "mslug2"));
    assert(!strcmp(v.hint, slot > 0 ? "Restoring checkpoint" : "Starting new game"));
    assert(!games_run());
    games_leave();
}

int main(void)
{
    char tmp[] = "/tmp/wb-state-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp));
    const char *dirs[] = {"mock-sd", "mock-sd/usr", "mock-sd/usr/games", "mock-sd/mnt",
        "mock-sd/mnt/FunKey", "mock-sd/mnt/FunKey/.sdlretro",
        "mock-sd/mnt/FunKey/.sdlretro/cores", "mock-sd/mnt/FunKey/.picoarch",
        "mock-sd/mnt/FunKey/.picoarch/data", BASE};
    const char *files[] = {"mock-sd/usr/games/picoarch",
        "mock-sd/mnt/FunKey/.sdlretro/cores/fbalpha2012_libretro.so",
        BASE "/mslug2.st99", BASE "/mslug2.st2", BASE "/mslug2.st99.bmp",
        BASE "/mslug2.fs", BASE "/mslug.st0", BASE "/mslug2.st1"};
    for (size_t i=0; i<sizeof(dirs)/sizeof(*dirs); ++i) assert(!mkdir(dirs[i],0700));
    for (size_t i=0; i<sizeof(files)/sizeof(*files); ++i) {
        FILE *f=fopen(files[i],"w");
        assert(f);
        if (i!=7) assert(fputs("data",f)>=0);
        assert(!fclose(f));
    }
    assert(!chmod(files[0],0700));
    choose(100,0);
    choose(3,1);
    choose(-1,2);
    for (size_t i=0; i<sizeof(files)/sizeof(*files); ++i) assert(!unlink(files[i]));
    for (size_t i=sizeof(dirs)/sizeof(*dirs); i; --i) assert(!rmdir(dirs[i-1]));
    assert(!chdir("/") && !rmdir(tmp));
}
