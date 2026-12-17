#ifndef WB_SHELF_H
#define WB_SHELF_H

#include <stdbool.h>

/* Paths are UTF-8, relative to the catalog system folder. IDs, never
 * executables, are persisted. Pointers are valid until the next edit. */
struct shelf_game {
    const char *system, *path, *emulator;
};

/* Existing storage folder, or NULL for a memory-only session.
 * Mutations return zero on success and negative errno on failure. */
int shelf_init(const char *directory);
void shelf_close(void);
int shelf_count(bool favorites);
const struct shelf_game *shelf_get(bool favorites, int index);
bool shelf_favorite(const char *system, const char *path);
int shelf_toggle(const char *system, const char *path);
int shelf_recent(const char *system, const char *path, const char *emulator);
const char *shelf_default(const char *system);
int shelf_set_default(const char *system, const char *emulator);

#endif
