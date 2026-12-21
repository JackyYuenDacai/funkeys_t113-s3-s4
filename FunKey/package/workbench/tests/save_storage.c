/* Exercise the handheld storage code on a fresh tmpfs tree. The fake card
 * and the sentinel outside it are both private to this test. */
#define _XOPEN_SOURCE 700
#undef NDEBUG
#include "save_storage.h"
#include <assert.h>
#include <ftw.h>
#include <glib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CARD "card"
#define BACKUPS CARD "/Save backups"
#define STATES "Nintendo DS/states"
#define GAME STATES "/Game 00.dss"
#define LIVE CARD "/" GAME
#define PORT_DATA "FunKey/.miyoo64/Kirby64/data"
#define EEPROM PORT_DATA "/eeprom.bin"

static void put(const char *path, const void *bytes, size_t n)
{
    FILE *f = fopen(path, "wb");
    assert(f && fwrite(bytes, 1, n, f) == n && !fclose(f));
}

static void expect(const char *path, const void *bytes, size_t n)
{
    char *data;
    gsize size;
    assert(g_file_get_contents(path, &data, &size, NULL));
    assert(size == n && !memcmp(data, bytes, n));
    g_free(data);
}

static const struct save_entry *find(const struct save_list *list, const char *path)
{
    for (int i = 0; i < list->count; i++)
        if (!strcmp(list->items[i].path, path)) return &list->items[i];
    return NULL;
}

static void rejected(const char *session)
{
    struct save_list files = {0};
    assert(save_verify(CARD, session, &files) < 0);
    assert(!files.count);
    save_free(&files);
}

static void check_eeprom(const char *session, const struct save_list *files)
{
    char undo[SAVE_NAME], redo[SAVE_NAME];
    const struct save_entry *eeprom = find(files, EEPROM);
    assert(eeprom && eeprom->bytes == 4);
    assert(!find(files, "eeprom.bin") && !find(files, PORT_DATA "/rom.bin"));
    g_autofree char *copy = g_build_filename(BACKUPS, session, EEPROM, NULL);
    expect(copy, "old\0", 4);
    put(CARD "/" EEPROM, "new\0", 4);
    put(copy, "bad\0", 4);
    rejected(session);
    assert(save_restore(CARD, session, eeprom, undo) < 0);
    expect(CARD "/" EEPROM, "new\0", 4);
    put(copy, "old\0", 4);
    assert(!save_restore(CARD, session, eeprom, undo) && *undo);
    expect(CARD "/" EEPROM, "old\0", 4);
    struct save_list previous = {0};
    assert(!save_verify(CARD, undo, &previous) && previous.count == 1);
    assert(!save_restore(CARD, undo, find(&previous, EEPROM), redo) && *redo);
    expect(CARD "/" EEPROM, "new\0", 4);
    save_free(&previous);
}

/* Supply correct file and manifest digests for a path forged on the USB
 * host, so this checks path validation independently of SHA. */
static void reject_path(const char *session, char *path)
{
    char undo[SAVE_NAME];
    g_autofree char *copy = g_build_filename(BACKUPS, session, path, NULL);
    put(copy, "data", 4);
    g_autofree char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA256, "data", 4);
    g_autofree char *line = g_strdup_printf("%s  %s\n", hash, path);
    g_autofree char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA256, line, -1);
    g_autofree char *body = g_strdup_printf("%s# %s\n", line, sum);
    g_autofree char *manifest = g_build_filename(BACKUPS, session, "checksums.sha256", NULL);
    put(manifest, body, strlen(body));
    rejected(session);
    struct save_entry forged = {.path = path, .bytes = 4};
    strcpy(forged.digest, hash);
    assert(save_restore(CARD, session, &forged, undo) < 0);
}

static void check_paths(const char *session, const struct save_entry *game)
{
    char undo[SAVE_NAME];
    /* Neither a final symlink nor a symlink higher in the target path may
     * redirect a restore, even if the card changed after verification. */
    assert(!mkdir("outside", 0700));
    put("outside/Game 00.dss", "keep", 4);
    assert(!unlink(LIVE));
    assert(!symlink("../../../outside/Game 00.dss", LIVE));
    assert(save_restore(CARD, session, game, undo) < 0);
    assert(!unlink(LIVE));
    assert(!rename(CARD "/" STATES, CARD "/original"));
    assert(!symlink("../../outside", CARD "/" STATES));
    assert(save_restore(CARD, session, game, undo) < 0);
    expect("outside/Game 00.dss", "keep", 4);
    assert(!unlink(CARD "/" STATES));
    assert(!rename(CARD "/original", CARD "/" STATES));

    reject_path(session, "eeprom.bin");
    expect(CARD "/eeprom.bin", "unrelated", 9);
    reject_path(session, PORT_DATA "/rom.bin");
    expect(CARD "/" PORT_DATA "/rom.bin", "rom", 3);
    put("escape.sav", "keep", 4);
    reject_path(session, "../escape.sav");
    expect("escape.sav", "keep", 4);
}

static int cleanup(const char *path, const struct stat *st, int kind, struct FTW *walk)
{
    (void)st; (void)kind; (void)walk;
    return remove(path);
}

int main(void)
{
    char tmp[] = "/dev/shm/wb-save-XXXXXX";
    assert(mkdtemp(tmp) && !chdir(tmp) && !mkdir(CARD, 0700));
    struct save_list sessions = {0}, files = {0}, previous = {0};
    char first[SAVE_NAME], second[SAVE_NAME], undo[SAVE_NAME];
    assert(save_sessions("/", &sessions) < 0);
    assert(!save_create(CARD, first));
    assert(!save_sessions(CARD, &sessions) && !sessions.count);
    save_free(&sessions);

    assert(!mkdir(CARD "/Nintendo DS", 0700) && !mkdir(CARD "/" STATES, 0700));
    unsigned char state[65537];
    for (size_t i = 0; i < sizeof(state); i++) state[i] = (unsigned char)i;
    put(LIVE, state, sizeof(state));
    const char *names[] = {"Game.DSS", "Game.dsv", "Game.sav", "Game.srm",
                           "Game.state", "Game.state0", "Game.st1"};
    for (size_t i = 0; i < G_N_ELEMENTS(names); i++) {
        g_autofree char *path = g_build_filename(CARD, names[i], NULL);
        put(path, "save", 4);
    }
    put(CARD "/Game.nds", "rom", 3);
    put(CARD "/Game.dss.tmp", "tmp", 3);
    assert(!g_mkdir_with_parents(CARD "/" PORT_DATA, 0700));
    put(CARD "/" EEPROM, "old\0", 4);
    put(CARD "/eeprom.bin", "unrelated", 9);
    put(CARD "/" PORT_DATA "/rom.bin", "rom", 3);
    assert(!symlink("Game.sav", CARD "/alias.sav") && !symlink(".", CARD "/loop"));
    int count = 2 + G_N_ELEMENTS(names);
    assert(save_create(CARD, first) == count);
    assert(save_create(CARD, second) == count && strcmp(first, second));
    assert(!save_sessions(CARD, &sessions) && sessions.count == 2);
    assert(find(&sessions, first) && find(&sessions, second));
    save_free(&sessions);
    assert(!save_verify(CARD, first, &files) && files.count == count);
    check_eeprom(first, &files);
    for (size_t i = 0; i < G_N_ELEMENTS(names); i++) assert(find(&files, names[i]));
    const struct save_entry *game = find(&files, GAME);
    assert(game && game->bytes == sizeof(state));
    g_autofree char *hash = g_compute_checksum_for_data(G_CHECKSUM_SHA256, state, sizeof(state));
    assert(!strcmp(game->digest, hash));

    /* Verify the original survives a failed restore, including a same-size
     * change made after verification, and a source symlink to matching data. */
    g_autofree char *copy = g_build_filename(BACKUPS, first, GAME, NULL);
    expect(copy, state, sizeof(state));
    put(LIVE, "newer", 5);
    state[50000] ^= 1;
    put(copy, state, sizeof(state));
    rejected(first);
    assert(save_restore(CARD, first, game, undo) < 0);
    expect(LIVE, "newer", 5);
    state[50000] ^= 1;
    assert(!unlink(copy));
    put("source", state, sizeof(state));
    assert(!symlink("../../../../../source", copy));
    rejected(first);
    assert(save_restore(CARD, first, game, undo) < 0);
    expect(LIVE, "newer", 5);
    assert(!unlink(copy));
    put(copy, state, sizeof(state));

    assert(!save_restore(CARD, first, game, undo) && *undo);
    expect(LIVE, state, sizeof(state));
    assert(!save_verify(CARD, undo, &previous) && previous.count == 1);
    const struct save_entry *old = find(&previous, GAME);
    assert(old && old->bytes == 5);
    assert(!unlink(LIVE));
    char unused[SAVE_NAME] = "stale";
    assert(!save_restore(CARD, undo, old, unused) && !*unused);
    expect(LIVE, "newer", 5);
    save_free(&previous);

    assert(!mkdir(BACKUPS "/Session-ABCDEF", 0700));
    put(BACKUPS "/Session-ABCDEF/old.sav", "data", 4);
    rejected("Session-ABCDEF");
    rejected("../Nintendo DS");
    g_autofree char *manifest = g_build_filename(BACKUPS, second, "checksums.sha256", NULL);
    assert(!truncate(manifest, 20));
    rejected(second);
    check_paths(first, game);
    save_free(&files);

    assert(!chdir("/") && !nftw(tmp, cleanup, 16, FTW_DEPTH | FTW_PHYS | FTW_MOUNT));
    puts("Save storage tests passed");
    return 0;
}
