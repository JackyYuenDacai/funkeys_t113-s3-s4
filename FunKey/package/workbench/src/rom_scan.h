#ifndef WB_ROM_SCAN_H
#define WB_ROM_SCAN_H

#include <stdbool.h>
#include <stddef.h>

/* Stored paths are relative to the system directory, with '/' separators.
 * ROM_PATH_MAX includes the terminating NUL. Zero-initialize before use. */
#define ROM_PATH_MAX 1024
struct rom_list {
    char **paths;
    size_t count;
    bool truncated;
};

/* Replace the previous results. Accept sees the original filename, without
 * its path. Returns zero on success or negative errno for an unusable root
 * or allocation failure. Check truncated for skipped subtrees or limits. */
int rom_scan(struct rom_list *list, const char *root, int system,
             bool (*accept)(int system, const char *filename));
void rom_free(struct rom_list *list);

#endif
