/* The Dingux driver dispatches Menu from KeyboardCommands between frames.
 * Keep the driver's lifecycle hooks without allocating another framebuffer. */
#include "dingoo.h"
#include "../../driver.h"
#include "menu.h"
#include "t113_legacy_menu.h"

int stop_menu_loop;

void init_menu_SDL() {}
void deinit_menu_SDL() {}
int launch_resume_menu_loop() { return RESUME_YES; }

static int t113_slot_used(int slot)
{
    return t113_slot_file(FCEU_MakeFName(FCEUMKF_STATE, slot, NULL).c_str());
}

void run_menu_loop()
{
    int slot = 0;
    bool states = FCEU_IsValidUI(FCEUI_SAVESTATE) && FCEU_IsValidUI(FCEUI_LOADSTATE);
    switch (t113_game_menu(states ? t113_slot_used : NULL, &slot)) {
    case 'S':
        FCEUI_SelectState(slot, 0);
        FCEUI_SaveState(NULL);
        break;
    case 'L':
        FCEUI_SelectState(slot, 0);
        FCEUI_LoadState(NULL);
        break;
    case 'R':
        FCEUI_ResetNES();
        break;
    case 'Q':
        if (quick_save_file && states) FCEUI_SaveState(quick_save_file);
        /* KeyboardCommands waits for key release after a menu. Once
         * CloseGame tears down SDL, input is no longer available. */
        CloseGame();
        FCEUI_Kill();
        SDL_Quit();
        exit(EXIT_SUCCESS);
    }
}
