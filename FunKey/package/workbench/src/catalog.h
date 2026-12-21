#ifndef WB_CATALOG_H
#define WB_CATALOG_H

#include <stdbool.h>

struct wb_system {
    const char *id, *name, *dir;
};
extern const struct wb_system wb_systems[];
extern const int wb_system_count;

#define WB_EMU_MAX 16
struct wb_emulator {
    const char *id, *name, *exe, *core;
    const char *args[8];  /* NULL-terminated options before the ROM */
    bool available;
    /* Launch choice only. 0 keeps the emulator default, -1 boots from
     * the beginning and 1..100 address PicoArch slots 0..99. */
    int checkpoint;
};

/* System indices refer to wb_systems. Stable IDs are for preferences. */
int wb_rom_platform(int system, const char *filename);
bool wb_rom_matches(int system, const char *filename);
/* Check the core's supported folders/formats without probing installed files.
 * A NULL filename includes every format the system can host. */
bool wb_core_matches(int system, const char *core, const char *filename);

/* A NULL filename lists all choices for the system. Entries include missing
 * installations so the UI can explain what a game needs. All returned strings
 * have static lifetime. An optional test root prefixes file checks only. */
int wb_emulators(int system, const char *filename, const char *root,
                 struct wb_emulator *out, int cap);

#endif
