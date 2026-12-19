#undef NDEBUG
#include "../src/catalog.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define make_dir(path) _mkdir(path)
#define drop_dir(path) _rmdir(path)
#define pid() _getpid()
#else
#include <sys/stat.h>
#include <unistd.h>
#define make_dir(path) mkdir(path, 0700)
#define drop_dir(path) rmdir(path)
#define pid() getpid()
#endif

static int system_id(const char *id)
{
    for (int i = 0; i < wb_system_count; i++)
        if (!strcmp(id, wb_systems[i].id)) return i;
    assert(0);
    return -1;
}

static void fixture(const char *path)
{
    FILE *fp = fopen(path, "wb");
    assert(fp);
    assert(fclose(fp) == 0);
}

int main(void)
{
    struct wb_emulator list[WB_EMU_MAX];
    char root[64], path[256];
    snprintf(root, sizeof(root), "catalog-fixture-%ld", (long)pid());
    assert(make_dir(root) == 0);
    for (int i = 0; i < wb_system_count; ++i) {
        assert(!strncmp(wb_systems[i].dir, "/mnt/", 5));
        for (int j = 0; j < i; ++j) {
            assert(strcmp(wb_systems[i].id, wb_systems[j].id));
            assert(strcmp(wb_systems[i].dir, wb_systems[j].dir));
        }
        int n = wb_emulators(i, NULL, root, list, WB_EMU_MAX);
        assert(n > 0 && n < WB_EMU_MAX);
        for (int j = 0; j < n; ++j) {
            assert(!list[j].available);
            assert(!strncmp(list[j].exe, "/usr/games/", 11));
            assert(!list[j].args[7]);
            for (int k = 0; k < j; ++k) assert(strcmp(list[j].id, list[k].id));
        }
    }
    int n64 = system_id("n64");
    assert(!strcmp(wb_systems[n64].dir, "/mnt/N64"));
    assert(wb_rom_matches(n64, "Title.Z64") && wb_rom_matches(n64, "Title.v64"));
    assert(!wb_rom_matches(n64, "Title.zip"));
    assert(wb_emulators(n64, "Title.n64", root, list, WB_EMU_MAX) == 1);
    assert(!strcmp(list[0].id, "miyoo64") && !list[0].core && !list[0].available);
    int gba = system_id("gba"), ps = system_id("ps1");
    assert(!wb_rom_matches(gba, ".gba"));
    assert(!wb_rom_matches(gba, "cover.gba.png"));
    assert(!wb_rom_matches(gba, "game.gb"));
    assert(!wb_rom_matches(-1, "game.gba"));
    assert(wb_rom_matches(gba, "Sub/It's My Game.GbA"));
    assert(wb_rom_matches(system_id("gg"), "Nibbles.GG"));
    assert(wb_rom_matches(system_id("ngp"), "Diamond Run!.NGP"));
    assert(wb_rom_matches(system_id("nds"), "test.nds"));
    assert(wb_rom_platform(ps, "Game.NdS") == system_id("nds"));
    assert(wb_rom_platform(ps, "image.bin") == ps);
    assert(wb_rom_platform(ps, NULL) == ps);
    assert(wb_emulators(ps, "image.bin", root, list, WB_EMU_MAX) == 2);
    assert(!strcmp(list[1].args[0], "-frameskip") && !strcmp(list[1].args[1], "-cdfile"));
    int n = wb_emulators(ps, "Game.nds", root, list, WB_EMU_MAX);
    assert(n >= 1);
    for (int j = 0; j < n; j++) assert(!strstr(list[j].id, "pcsx"));
    assert(!wb_emulators(ps, "test.nes", root, list, WB_EMU_MAX));
    assert(!wb_emulators(gba, "test.gba", root, list, 0));

    const char *dirs[] = {"/usr", "/usr/games", "/mnt", "/mnt/Libretro", "/mnt/Libretro/cores"};
    for (int i = 0; i < 5; i++) {
        snprintf(path, sizeof(path), "%s%s", root, dirs[i]);
        assert(make_dir(path) == 0);
    }
    const char *ds_dirs[] = {"/usr/games/drastic", "/usr/games/drastic/hack",
                             "/usr/games/drastic/hack/lib"};
    const char *ds_files[] = {"/usr/games/drastic/launch.sh", "/usr/games/drastic/drastic",
                              "/usr/games/drastic/hack/lib/ld-linux-armhf.so.3"};
    for (int i = 0; i < 3; ++i) {
        snprintf(path, sizeof(path), "%s%s", root, ds_dirs[i]);
        assert(make_dir(path) == 0);
        snprintf(path, sizeof(path), "%s%s", root, ds_files[i]);
        fixture(path);
        assert(wb_emulators(system_id("nds"), "Game.nds", root, list, 1) == 1);
        assert(!strcmp(list[0].id, "drastic") && list[0].available == (i == 2));
    }
    for (int i = 2; i >= 0; --i) {
        snprintf(path, sizeof(path), "%s%s", root, ds_files[i]);
        assert(!remove(path));
        snprintf(path, sizeof(path), "%s%s", root, ds_dirs[i]);
        assert(!drop_dir(path));
    }
    char pico[256], native[256], core[256];
    snprintf(pico, sizeof(pico), "%s/usr/games/picoarch", root);
    snprintf(native, sizeof(native), "%s/usr/games/gpsp", root);
    snprintf(core, sizeof(core), "%s/mnt/Libretro/cores/gpsp_libretro.so", root);
    fixture(pico);
    fixture(native);
    assert(wb_emulators(gba, "test.gba", root, list, WB_EMU_MAX) == 2);
    assert(!list[0].available && list[1].available && !list[1].core);
    fixture(core);
    assert(wb_emulators(gba, "test.gba", root, list, 1) == 1);
    assert(list[0].available && !strcmp(list[0].core, "/mnt/Libretro/cores/gpsp_libretro.so"));
    assert(!remove(core) && !remove(native) && !remove(pico));
    for (int i = 4; i >= 0; i--) {
        snprintf(path, sizeof(path), "%s%s", root, dirs[i]);
        assert(drop_dir(path) == 0);
    }
    assert(drop_dir(root) == 0);
    puts("Catalog checks passed");
    return 0;
}
