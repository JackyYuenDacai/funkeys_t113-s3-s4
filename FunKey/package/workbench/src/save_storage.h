#ifndef WB_SAVE_STORAGE_H
#define WB_SAVE_STORAGE_H

#include <stdint.h>

/* Keep a bounded index. File contents stream through a single small buffer. */
enum { SAVE_NAME = 48, SAVE_PATH = 1024, SAVE_COUNT = 4096 };
struct save_entry {
    char *path;
    char digest[65];
    uint64_t bytes;
};
struct save_list {
    struct save_entry *items;
    int count;
};

void save_free(struct save_list *list);
int save_sessions(const char *mount, struct save_list *out);
/* Returns the number of files copied and verified, or a negative errno. */
int save_create(const char *mount, char session[SAVE_NAME]);
int save_verify(const char *mount, const char *session, struct save_list *out);
/* Only restore an item selected from a verified snapshot. The old file, if
 * any, becomes a separate, verified snapshot before the atomic replacement. */
int save_restore(const char *mount, const char *session, const struct save_entry *item,
                 char undo[SAVE_NAME]);

#endif
