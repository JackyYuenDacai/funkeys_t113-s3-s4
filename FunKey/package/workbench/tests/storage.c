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
    assert(wb_save_log("../other", can, sizeof(can) - 1) == -EINVAL);
    assert(!wb_save_log("can", can, sizeof(can) - 1));
    assert(!wb_save_log("can", can, sizeof(can) - 1));
    assert(!wb_save_log("serial", bytes, sizeof(bytes)));
    assert(wb_logs(names, 4) == 3);
    assert(strcmp(names[0], names[1]) > 0 && strcmp(names[1], names[2]) > 0);
    assert(wb_logs(rows, 1) == 1 && !strcmp(rows[0], names[0]));
    assert(wb_read_log("../controls-v1", rows, 4) == -EINVAL);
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
    const char part[] = "20260601-150522-001-rec-000003.csv";
    int session = wb_open_log_directory();
    assert(session >= 0);
    int segment = openat(session, part, NEW_FILE, 0644);
    const char mark[] = "elapsed_ms,source,bookmark\n200,MARK,1\n";
    assert(segment >= 0 && !write_all(segment, mark, sizeof mark - 1));
    assert(wb_logs(names, 4) == 1 && !strcmp(names[0], part));
    assert(wb_read_log(part, rows, 4) == 2 && !strcmp(rows[1], "200,MARK,1"));
    assert(wb_read_log("20260601-150522-001-rec-00/003.csv", rows, 4) == -EINVAL);
    assert(!unlinkat(session, part, 0) && !close(session));
    const char csv[] = "elapsed_ms,dir,hex,text\n35,TX,41,|A\n";
    assert(!wb_save_log("serial-csv", csv, sizeof(csv)-1));
    assert(!wb_save_log("can-csv", csv, sizeof(csv)-1));
    assert(wb_logs(names, 4) == 2);
    for (int i = 0; i < 2; ++i) {
        assert(strstr(names[i], ".csv"));
        assert(wb_read_log(names[i], rows, 4) == 2);
        assert(!strcmp(rows[0], "elapsed_ms,dir,hex,text") && !strcmp(rows[1], "35,TX,41,|A"));
        assert(!unlinkat(logs, names[i], 0));
    }
    close(logs);
    struct controls a, b;
    assert(!controls_load(&a) && a.enabled && a.binding[SWIPE_DOWN] == SYSTEM_MENU);
    a.binding[THREE_HOLD] = OPEN_SETTINGS;
    a.binding[TWO_DOWN] = SCREENSHOT;
    a.binding[SWIPE_UP] = DIMMER;
    a.level = 0;
    a.open = POP;
    assert(!controls_save(&a) && !controls_load(&b));
    assert(b.binding[THREE_HOLD] == OPEN_SETTINGS && b.binding[TWO_DOWN] == SCREENSHOT);
    assert(b.binding[SWIPE_UP] == DIMMER && b.open == POP && !b.level);
    a.enabled = 0;
    assert(!controls_save(&a) && !controls_load(&b) && !b.enabled);
    a.level = 6;
    assert(controls_save(&a) == -EINVAL);
    int settings = storage(false, false);
    char tmp[sizeof(bytes)];
    assert(wb_settings_write("../bad", bytes, sizeof(bytes)) == -EINVAL);
    assert(!wb_settings_write("controllers-v1", bytes, sizeof(bytes)));
    assert(!wb_settings_read("controllers-v1", tmp, sizeof(tmp)));
    assert(!memcmp(bytes, tmp, sizeof(bytes)));
    assert(wb_settings_read("controllers-v1", tmp, sizeof(tmp)-1) == -EINVAL);
    assert(!unlinkat(settings, "controllers-v1", 0));
    assert(!symlinkat("/dev/null", settings, "serial-presets-v1"));
    assert(wb_settings_read("serial-presets-v1", tmp, sizeof(tmp)) == -ELOOP);
    assert(!wb_settings_write("serial-presets-v1", bytes, sizeof(bytes)));
    assert(!wb_settings_read("serial-presets-v1", tmp, sizeof(tmp)));
    assert(!unlinkat(settings, "serial-presets-v1", 0));
    int fd = openat(settings, CONTROLS_FILE, O_WRONLY | O_TRUNC);
    assert(fd >= 0 && write(fd, "11234213\n",9)==9 && !close(fd));
    assert(!controls_load(&b) && b.binding[SWIPE_DOWN]==LOUDER && b.binding[TWO_DOWN]==DISABLED);
    assert(b.move==POP && b.open==TICK && b.level==3);
    uint8_t timeout=4;
    assert(!wb_settings_write("idle-sleep-v1",&timeout,1));
    timeout=0;
    assert(!wb_settings_read("idle-sleep-v1",&timeout,1) && timeout==4);
    assert(!unlinkat(settings, "idle-sleep-v1", 0));
    fd = openat(settings, CONTROLS_FILE, O_WRONLY | O_TRUNC);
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
