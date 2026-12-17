/* Linux host test. All writes are confined to one fresh tmpfs directory. */
#define _POSIX_C_SOURCE 200809L
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>

static char *test_mount;
#define WB_MOUNT test_mount
#include "../src/storage.c"

int main(void)
{
    char path[] = "/dev/shm/wb-storage-XXXXXX";
    char names[4][WB_COLS], rows[4][WB_COLS];
    const char can[] = "00:01:02.003 12345678 01 02 03 04 05 06 07 08\n";
    const char bytes[] = { 0, 10, 0x7f, (char)0xff };

    test_mount = "/";
    assert(storage(false, false) == -ENODEV);
    test_mount = mkdtemp(path);
    assert(test_mount);
    assert(wb_logs(names, 4) == 0);
    assert(!wb_games_enabled());
    assert(!wb_games_first(true) && wb_games_enabled());
    assert(!wb_games_first(false) && !wb_games_enabled());
    assert(wb_save_log("../other", can, sizeof(can) - 1) == -EINVAL);
    assert(!wb_save_log("can", can, sizeof(can) - 1));
    assert(!wb_save_log("can", can, sizeof(can) - 1));
    assert(!wb_save_log("serial", bytes, sizeof(bytes)));
    assert(wb_logs(names, 4) == 3);
    assert(strcmp(names[0], names[1]) > 0 && strcmp(names[1], names[2]) > 0);
    assert(wb_logs(rows, 1) == 1 && !strcmp(rows[0], names[0]));
    assert(wb_read_log("../games-first", rows, 4) == -EINVAL);
    int logs = storage(true, false);
    assert(logs >= 0);
    for (int i = 0; i < 3; i++) {
        assert(wb_read_log(names[i], rows, 4) == 1);
        if (strstr(names[i], ".bin"))
            assert(!strcmp(rows[0], "000000  00 0A 7F FF"));
        else
            assert(!strcmp(rows[0], "01:02.003 12345678 01 02 03 04 05 06 07 08"));
        assert(!unlinkat(logs, names[i], 0));
    }
    assert(!symlinkat("/dev/null", logs, names[0]));
    assert(wb_logs(names, 4) == 0);
    assert(wb_read_log(names[0], rows, 4) == -ELOOP);
    assert(!unlinkat(logs, names[0], 0));
    close(logs);
    struct controls a, b;
    assert(!controls_load(&a) && a.enabled && a.binding[SWIPE_DOWN] == SYSTEM_MENU);
    a.binding[SWIPE_UP] = DIMMER;
    a.level = 0;
    a.open = POP;
    assert(!controls_save(&a) && !controls_load(&b));
    assert(b.binding[SWIPE_UP] == DIMMER && b.open == POP && !b.level);
    a.enabled = 0;
    assert(!controls_save(&a) && !controls_load(&b) && !b.enabled);
    a.level = 6;
    assert(controls_save(&a) == -EINVAL);
    int settings = storage(false, false);
    int fd = openat(settings, CONTROLS_FILE, O_WRONLY | O_TRUNC);
    assert(fd >= 0 && write(fd, "19000000\n", 9) == 9 && !close(fd));
    assert(controls_load(&b) == -EINVAL && !b.enabled);
    assert(!unlinkat(settings, CONTROLS_FILE, 0));
    close(settings);
    int root = open(test_mount, DIR_FLAGS);
    assert(root >= 0);
    assert(!unlinkat(root, "FunKey/workbench/logs", AT_REMOVEDIR));
    assert(!unlinkat(root, "FunKey/workbench", AT_REMOVEDIR));
    assert(!unlinkat(root, "FunKey", AT_REMOVEDIR));
    close(root);
    assert(!rmdir(test_mount));
    puts("Storage tests passed");
    return 0;
}
