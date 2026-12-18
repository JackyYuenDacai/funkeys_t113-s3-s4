#undef NDEBUG
#include "save_manager.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static struct view view(void)
{
    struct view v = {0};
    save_manager_view(&v);
    return v;
}

static void complete(void)
{
    assert(view().selected == -1);
    assert(!save_manager_key(WB_B)); /* never leave during a write */
    save_manager_tap(0);
    assert(save_manager_tick());
    assert(!save_manager_tick());
}

int main(void)
{
    save_manager_open();
    complete();
    assert(!strcmp(view().lines[0], "Create verified backup"));
    save_manager_tap(2); /* corrupt snapshot */
    complete();
    assert(strstr(view().lines[9], "Verification failed"));
    save_manager_tap(1);
    complete();
    assert(strstr(view().subtitle, "Verified 3"));
    assert(strstr(view().lines[0], ".dss"));
    save_manager_tap(0);
    assert(view().selected == 7 && strstr(view().lines[7], "Cancel"));
    assert(!strcmp(view().lines[0], "FunKey/drastic/savestates/Drift_0.dss"));
    assert(strstr(view().subtitle, "185012 bytes"));
    save_manager_key(WB_A); /* safe default */
    assert(strstr(view().subtitle, "Verified 3"));
    save_manager_key(WB_START);
    complete();
    save_manager_key(WB_A);
    save_manager_tap(8);
    save_manager_tap(8); /* repeated tap cannot replace a file */
    assert(view().selected == 8 && !save_manager_tick());
    save_manager_key(WB_B);
    assert(strstr(view().subtitle, "Verified 3"));
    save_manager_key(WB_A);
    save_manager_key(WB_DOWN);
    save_manager_key(WB_A);
    complete();
    assert(strstr(view().lines[9], "Restored"));
    assert(strstr(view().lines[1], "Undo"));
    save_manager_key(WB_A);
    complete();
    assert(strstr(view().subtitle, "Verified 1"));
    save_manager_key(WB_A);
    assert(strstr(view().subtitle, "196820 bytes"));
    save_manager_key(WB_B);
    save_manager_key(WB_B);
    save_manager_tap(0);
    complete();
    assert(strstr(view().lines[9], "3 files backed up and verified"));
    save_manager_key(WB_A);
    complete();
    save_manager_key(WB_A);
    assert(strstr(view().subtitle, "185012 bytes"));
    save_manager_key(WB_B);
    save_manager_key(WB_B);
    for (int i = 0; i < 9; ++i) { save_manager_tap(0); complete(); }
    save_manager_key(WB_RIGHT);
    assert(strstr(view().lines[9], "Page 2"));
    save_manager_key(WB_LEFT);
    assert(strstr(view().lines[9], "Page 1"));
    assert(save_manager_key(WB_B));
    save_manager_close();
    puts("Save manager tests passed");
}
