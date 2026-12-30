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
#include "checkpoint_path.h"

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define make_dir(path) _mkdir(path)
#define drop_dir(path) _rmdir(path)
#define pid() _getpid()
#else
#define make_dir(path) mkdir(path,0700)
#define drop_dir(path) rmdir(path)
#define pid() getpid()
#endif

#define BASE "mock-sd/mnt/FunKey/.picoarch/data/fbalpha2012"
#define TITLE "NEO GEO/mslug2.zip"
#define COPY "US/mslug2.zip"
#define LIBRARY "mock-sd/mnt/Libretro/"
static int expected;
static const char *selected;
const char *wb_library_directory(void) { return NULL; }
int wb_play(const struct wb_emulator *e, const char *rom, char *error, size_t size)
{
    (void)error; (void)size;
    assert(!strncmp(rom, LIBRARY, strlen(LIBRARY)));
    assert(!strcmp(rom + strlen(LIBRARY), selected));
    assert(!strcmp(e->id, "lr-fbalpha2012"));
    assert(e->checkpoint == expected);
    return 0;
}

static void choose(const char *title, int slot, int row)
{
    selected = title;
    games_enter();
    assert(!shelf_recent("arcade", title, "lr-fbalpha2012"));
    games_open_recent();
    games_key(WB_A);
    struct view v = {0};
    games_view(&v);
    assert(!strstr(v.hint, "Paused?")); /* FB Alpha checkpoints keep the navigation hint. */
    if (!slot) {
        assert(!strcmp(v.lines[0], "Play") && v.cards[0].icon == GI_WARN);
        assert(!strcmp(v.lines[1], "Choose emulator"));
        games_leave();
        return;
    }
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

static void nes_resume(void)
{
    games_enter();
    assert(!shelf_recent("nes", "Demo.nes", "lr-fceumm"));
    games_open_recent();
    games_key(WB_A);
    struct view v = {0};
    games_view(&v);
    assert(!strcmp(v.lines[0], "Continue"));
    assert(strstr(v.cards[0].detail, "Save slot 3") && strchr(v.cards[0].detail, ':'));
    assert(strstr(v.hint, "Paused? Press Start or DS4 Options"));
    games_key(WB_DOWN);
    games_key(WB_DOWN);
    games_view(&v);
    assert(!strcmp(v.lines[v.selected], "Start new game") && !strstr(v.hint, "Paused?"));
    games_tap(0);
    games_view(&v);
    assert(v.loading && strstr(v.hint, "Restoring checkpoint") && strstr(v.hint, "DS4 Options"));
    games_leave();
}

static void write_file(const char *name, bool empty)
{
    FILE *f = fopen(name, "wb");
    assert(f);
    if (!empty) assert(fputs("data", f) >= 0);
    assert(!fclose(f));
}

static void collisions(void)
{
    char a[256], b[256], file[280];
    assert(checkpoint_prefix(a, sizeof(a), "mock-sd", "absent/core/", "fbalpha2012",
                             "/mnt/Libretro/" TITLE, true) == CHECKPOINT_READ_ONLY);
    assert(strstr(a, "absent/core/rom-"));
    /* Even without an old save, two new titles must never share a slot. */
    assert(checkpoint_prefix(a, sizeof(a), "mock-sd", BASE "/", "fbalpha2012",
                             "/mnt/Libretro/US/Title.zip", false) == CHECKPOINT_EMPTY);
    assert(checkpoint_prefix(a, sizeof(a), "mock-sd", BASE "/", "fbalpha2012",
                             "/mnt/Libretro/US/Title.zip", true) == CHECKPOINT_PRIVATE);
    assert(checkpoint_prefix(b, sizeof(b), "mock-sd", BASE "/", "fbalpha2012",
                             "/mnt/Libretro/US/Title.7z", true) == CHECKPOINT_PRIVATE);
    assert(strcmp(a, b));
    *strrchr(a, '/') = *strrchr(b, '/') = 0;
    assert(!drop_dir(a) && !drop_dir(b));
    write_file(LIBRARY COPY, false);
    choose(TITLE, 0, 0);
    choose(COPY, 0, 0);
    /* Exercise the same path selection PicoArch uses with creation enabled. */
    assert(checkpoint_prefix(a, sizeof(a), "mock-sd", BASE "/", "fbalpha2012",
                             "/mnt/Libretro/" TITLE, true) == CHECKPOINT_AMBIGUOUS);
    assert(checkpoint_prefix(b, sizeof(b), "mock-sd", BASE "/", "fbalpha2012",
                             "/mnt/Libretro/" COPY, true) == CHECKPOINT_AMBIGUOUS);
    assert(strcmp(a, b));
    snprintf(file, sizeof(file), "%s.st99", a);
    write_file(file, false);
    snprintf(file, sizeof(file), "%s.st3", b);
    write_file(file, false);
    choose(TITLE, 100, 0);
    choose(COPY, 4, 0);
    assert(!unlink(LIBRARY TITLE));
    choose(COPY, 4, 0); /* Do not revert to the legacy save after removal. */
    assert(!unlink(file));
    snprintf(file, sizeof(file), "%s.st99", a);
    assert(!unlink(file));
    *strrchr(a, '/') = *strrchr(b, '/') = 0;
    assert(!drop_dir(a) && !drop_dir(b) && !unlink(LIBRARY COPY));

    /* Different systems sharing one core and different file extensions. */
    write_file("mock-sd/mnt/Game Boy/Game.gb", false);
    assert(checkpoint_unique("mock-sd", "gambatte", "/mnt/Game Boy/Game.gb", "Game.gb", 4));
    write_file("mock-sd/mnt/Game Boy Color/GAME.gbc", false);
    assert(!checkpoint_unique("mock-sd", "gambatte", "/mnt/Game Boy/Game.gb", "Game.gb", 4));
    assert(!unlink("mock-sd/mnt/Game Boy/Game.gb"));
    assert(!unlink("mock-sd/mnt/Game Boy Color/GAME.gbc"));
}

int main(void)
{
    char tmp[64];
    snprintf(tmp, sizeof(tmp), "wb-state-%ld", (long)pid());
    assert(!make_dir(tmp) && !chdir(tmp));
    const char *dirs[] = {"mock-sd", "mock-sd/usr", "mock-sd/usr/games", "mock-sd/mnt",
        "mock-sd/mnt/Libretro", LIBRARY "NEO GEO", LIBRARY "US",
        "mock-sd/mnt/Game Boy", "mock-sd/mnt/Game Boy Color",
        "mock-sd/mnt/FunKey", "mock-sd/mnt/FunKey/.sdlretro",
        "mock-sd/mnt/FunKey/.sdlretro/cores", "mock-sd/mnt/FunKey/.picoarch",
        "mock-sd/mnt/FunKey/.picoarch/data", BASE,
        "mock-sd/mnt/NES", "mock-sd/mnt/FunKey/.picoarch/data/fceumm"};
    const char *files[] = {"mock-sd/usr/games/picoarch",
        "mock-sd/mnt/FunKey/.sdlretro/cores/fbalpha2012_libretro.so",
        BASE "/mslug2.st99", BASE "/mslug2.st2", BASE "/mslug2.st99.bmp",
        BASE "/mslug2.fs", BASE "/mslug.st0", BASE "/mslug2.st1",
        "mock-sd/mnt/NES/Demo.nes", "mock-sd/mnt/FunKey/.sdlretro/cores/fceumm_libretro.so",
        "mock-sd/mnt/FunKey/.picoarch/data/fceumm/Demo.st2"};
    for (size_t i=0; i<sizeof(dirs)/sizeof(*dirs); ++i) assert(!make_dir(dirs[i]));
    for (size_t i=0; i<sizeof(files)/sizeof(*files); ++i) write_file(files[i], i == 7);
    write_file(LIBRARY TITLE, false);
    choose(TITLE,100,0);
    choose(TITLE,3,1);
    choose(TITLE,-1,2);
    nes_resume();
    collisions();
    for (size_t i=0; i<sizeof(files)/sizeof(*files); ++i) assert(!unlink(files[i]));
    for (size_t i=sizeof(dirs)/sizeof(*dirs); i; --i) assert(!drop_dir(dirs[i-1]));
    assert(!chdir("..") && !drop_dir(tmp));
}
