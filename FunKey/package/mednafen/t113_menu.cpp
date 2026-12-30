/* The frontend owns the SDL pump on its main thread. The emulation
 * thread handles menu commands between frames, alongside command keys. */
#include "main.h"
#include "../general.h"
#include "t113_legacy_menu.h"

extern volatile int pumpWrap_disabled;
int need_screen_cleared;
int stop_menu_loop;

void init_menu_SDL() {}
void deinit_menu_SDL() {}
int launch_resume_menu_loop() { return RESUME_YES; }

static int t113_slot_used(int slot)
{
    try {
        return t113_slot_file(MDFN_MakeFName(MDFNMKF_STATE, slot, NULL).c_str());
    } catch (const std::exception &) {
        return -1;
    }
}

void run_menu_loop()
{
    if (!MDFNGameInfo) return;
    int slot = 0;
    pumpWrap_disabled = 1;
    int command = t113_game_menu(MDFNGameInfo->StateAction ? t113_slot_used : NULL, &slot);
    pumpWrap_disabled = 0;
    switch (command) {
    case 'S':
        MDFNI_SelectState(slot);
        MDFNI_SaveState(NULL, NULL, NULL, NULL, NULL);
        break;
    case 'L':
        MDFNI_SelectState(slot);
        MDFNI_LoadState(NULL, NULL);
        break;
    case 'R':
        MDFNI_Reset();
        break;
    case 'Q':
        if (quick_save_file && MDFNGameInfo->StateAction)
            MDFNI_SaveState(quick_save_file, NULL, NULL, NULL, NULL);
        MainRequestExit();
        break;
    }
}
