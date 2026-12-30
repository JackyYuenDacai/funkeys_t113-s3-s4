/* gpSP v1.2.3-funkey-s. Keep the game's own save paths and file format. */
#include "common.h"
#include "menu.h"
#include "t113_legacy_menu.h"
#include <limits.h>

int stop_menu_loop;
int volume_percentage = 50, brightness_percentage = 50;

/* Workbench owns the framebuffer and menu assets while the game is stopped. */
void init_menu_SDL(void) {}
void deinit_menu_SDL(void) {}
int launch_resume_menu_loop(void) { return RESUME_YES; }

static int t113_slot_used(int slot)
{
    /* make_rpath() replaces the final extension in a 512-byte buffer. */
    char path[512];
    const char *base = strrchr(gamepak_filename, '/');
    if (!base) base = gamepak_filename;
    if (!mRomPath || !strrchr(base, '.') ||
        strlen(mRomPath) + strlen(base) + sizeof("/0.svs") > sizeof path)
        return -1;
    get_savestate_filename_noshot(slot, path);
    return t113_slot_file(path);
}

static int t113_save(const char *path)
{
    /* gpSP's void save_state() always writes the complete fixed-size
     * savestate_write_buffer. Keep the old file on a short SD write. */
    extern u8 savestate_write_buffer[506947];
    char temp[PATH_MAX];
    struct stat st;
    int n = snprintf(temp, sizeof temp, "%s.XXXXXX", path);
    if (n < 0 || (size_t)n >= sizeof temp) return 0;
    int fd = mkstemp(temp);
    if (fd < 0) return 0;
    close(fd);
    u16 *screen = copy_screen();
    save_state(temp, screen);
    free(screen);
    if (!stat(temp, &st) && st.st_size == sizeof savestate_write_buffer &&
        !rename(temp, path)) return 1;
    unlink(temp);
    return 0;
}

void run_menu_loop(void)
{
    char path[512];
    int slot = 0;
    int op = t113_game_menu(t113_slot_used, &slot);
    switch (op) {
    case 'S':
    case 'L':
        get_savestate_filename_noshot(slot, path);
        if (op == 'S' && !t113_save(path)) {
            set_hud_msg("SAVE FAILED", 2);
            break;
        }
        if (op == 'L') load_state(path);
        savestate_slot = slot;
        break;
    case 'R':
        reset_gba();
        reg[CHANGED_PC_STATUS] = 1;
        break;
    case 'Q':
        if (quick_save_file && !t113_save(quick_save_file))
            set_hud_msg("QUICK SAVE FAILED", 2);
        else
            quit();
        break;
    }
}
