/* Handheld save snapshots. The host may have edited the SD card while USB
 * storage was active. Pin directories with openat and never follow a link. */
#define _POSIX_C_SOURCE 200809L
#include "save_storage.h"
#include <glib.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define BACKUPS "Save backups"
#define MANIFEST "checksums.sha256"
#define PENDING ".checksums.tmp"
#define DIR_FLAGS (O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)
#define READ_FLAGS (O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW)
#define CREATE_FLAGS (O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW)
enum { MAX_DEPTH = 16, PATH_BUDGET = 1024 * 1024 };

void save_free(struct save_list *list)
{
    for (int i = 0; i < list->count; ++i) g_free(list->items[i].path);
    g_free(list->items);
    *list = (struct save_list){0};
}

static struct save_entry *append(struct save_list *list, const char *path)
{
    if (list->count % 32 == 0)
        list->items = g_renew(struct save_entry, list->items, list->count + 32);
    struct save_entry *e = &list->items[list->count++];
    *e = (struct save_entry){.path=g_strdup(path)};
    return e;
}

static int order(const void *a, const void *b)
{
    const struct save_entry *left = a, *right = b;
    return g_ascii_strcasecmp(left->path, right->path);
}

static bool is_save(const char *path, const char *name)
{
    /* This port stores its EEPROM alongside other data. A blanket .bin
     * rule would also allow ROMs and firmware to be restored. */
    if (!g_ascii_strcasecmp(path, "FunKey/.miyoo64/Kirby64/data/eeprom.bin")) return true;
    const char *ext = strrchr(name, '.');
    if (!ext || ext == name) return false;
    static const char *const types[] = {".sav",".srm",".mcd",".mcr",".rtc",".dsv",".dss",
                                       ".eep",".fcs",".frz",".sra",".fla",".brm"};
    for (size_t i=0; i<G_N_ELEMENTS(types); i++)
        if (!g_ascii_strcasecmp(ext, types[i])) return true;
    if (!g_ascii_strncasecmp(ext, ".state", 6)) ext += 6;
    else if (!g_ascii_strncasecmp(ext, ".st", 3) && g_ascii_isdigit(ext[3])) ext += 3;
    else return false;
    return strspn(ext, "0123456789") == strlen(ext);
}

static bool component(const char *name)
{
    size_t n = strlen(name);
    if (!n || name[n-1] == '.' || name[n-1] == ' ' || strpbrk(name, "/\\:") ||
        !g_utf8_validate(name, -1, NULL)) return false;
    for (; *name; name++) if ((unsigned char)*name < 32) return false;
    return true;
}

static bool valid_path(const char *path)
{
    if (!path || strlen(path) >= SAVE_PATH) return false;
    char copy[SAVE_PATH];
    strcpy(copy, path);
    char *part = copy;
    for (int depth = 0; depth <= MAX_DEPTH; depth++) {
        char *slash = strchr(part, '/');
        if (slash) *slash = 0;
        if (!component(part) || (!depth && !g_ascii_strcasecmp(part, BACKUPS))) return false;
        if (!slash) return is_save(path, part);
        part = slash + 1;
    }
    return false;
}

static bool valid_session(const char *name)
{
    return name && strlen(name) < SAVE_NAME && component(name) &&
           (g_str_has_prefix(name, "Session-") || g_str_has_prefix(name, "Undo-"));
}

static int sd_root(const char *mount)
{
    int fd = open(mount, DIR_FLAGS);
    if (fd < 0) return -errno;
    struct stat root, sd;
    int rc = stat("/", &root) || fstat(fd, &sd) ? -errno :
             root.st_dev == sd.st_dev ? -ENODEV : 0;
    if (!rc) return fd;
    close(fd);
    return rc;
}

static int child(int parent, const char *name, bool create)
{
    if (create) {
        if (!mkdirat(parent, name, 0700)) {
            if (fsync(parent)) return -errno;
        } else if (errno != EEXIST) return -errno;
    }
    int fd = openat(parent, name, DIR_FLAGS);
    if (fd < 0) return -errno;
    struct stat a, b;
    int rc = fstat(parent, &a) || fstat(fd, &b) ? -errno :
             a.st_dev == b.st_dev ? 0 : -EXDEV;
    if (!rc) return fd;
    close(fd);
    return rc;
}

/* Path already validated. Split only a private copy. */
static int parent_of(int base, const char *path, bool create)
{
    char copy[SAVE_PATH];
    strcpy(copy, path);
    int fd = dup(base);
    if (fd < 0) return -errno;
    char *part = copy, *slash;
    while ((slash = strchr(part, '/'))) {
        *slash = 0;
        int next = child(fd, part, create);
        close(fd);
        if (next < 0) return next;
        fd = next;
        part = slash + 1;
    }
    return fd;
}

static const char *leaf(const char *path)
{
    const char *end = strrchr(path, '/');
    return end ? end + 1 : path;
}

static int regular(int dir, const char *name)
{
    struct stat st;
    if (fstatat(dir, name, &st, AT_SYMLINK_NOFOLLOW)) return -errno;
    if (!S_ISREG(st.st_mode)) return -EINVAL;
    int fd = openat(dir, name, READ_FLAGS);
    if (fd < 0) return -errno;
    struct stat opened;
    if (fstat(fd, &opened) || !S_ISREG(opened.st_mode) ||
        st.st_dev != opened.st_dev || st.st_ino != opened.st_ino) {
        close(fd);
        return -EIO;
    }
    return fd;
}

static int input_file(int base, const char *path)
{
    int parent = parent_of(base, path, false);
    if (parent < 0) return parent;
    int fd = regular(parent, leaf(path));
    close(parent);
    return fd;
}

/* SHA-256 while streaming. Reject a file changed during the copy. */
static int stream(int in, int out, char digest[65], uint64_t *bytes)
{
    struct stat before, after;
    if (fstat(in, &before) || lseek(in, 0, SEEK_SET) < 0) return -errno;
    g_autoptr(GChecksum) sum = g_checksum_new(G_CHECKSUM_SHA256);
    unsigned char buf[16384];
    uint64_t total = 0;
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) return -errno;
        if (!n) break;
        g_checksum_update(sum, buf, n);
        total += n;
        for (ssize_t at = 0; out >= 0 && at < n;) {
            ssize_t wrote = write(out, buf+at, n-at);
            if (wrote < 0 && errno == EINTR) continue;
            if (wrote <= 0) return wrote < 0 ? -errno : -EIO;
            at += wrote;
        }
    }
    if (fstat(in, &after)) return -errno;
    if (before.st_size != after.st_size || total != (uint64_t)after.st_size ||
        before.st_mtim.tv_sec != after.st_mtim.tv_sec ||
        before.st_mtim.tv_nsec != after.st_mtim.tv_nsec) return -EIO;
    strcpy(digest, g_checksum_get_string(sum));
    if (bytes) *bytes = total;
    return 0;
}

/* Snapshots are read back in one pass by verify(). A replacement must pass
 * the same check on its temporary file before we can rename it. */
static int copy_file(int src, int dir, const char *name, char digest[65], bool read_back)
{
    int out = openat(dir, name, CREATE_FLAGS, 0600);
    if (out < 0) return -errno;
    int rc = stream(src, out, digest, NULL);
    char check[65];
    if (!rc && fsync(out)) rc = -errno;
    if (!rc && read_back) {
        rc = stream(out, -1, check, NULL);
        if (!rc && strcmp(check, digest)) rc = -EBADMSG;
    }
    if (close(out) && !rc) rc = -errno;
    if (rc) unlinkat(dir, name, 0);
    return rc;
}

/* Each line is a checksum, two spaces and the SD-relative file name.
 * The footer detects missing or modified entries, including a torn write. */
static int verify(int dir, const char *manifest, struct save_list *out)
{
    int fd = regular(dir, manifest);
    if (fd < 0) return fd == -ENOENT ? -ENODATA : fd;
    FILE *fp = fdopen(fd, "r");
    if (!fp) { int rc = -errno; close(fd); return rc; }
    char line[SAVE_PATH + 68];
    size_t names = 0;
    g_autoptr(GChecksum) sum = g_checksum_new(G_CHECKSUM_SHA256);
    int rc = -EBADMSG;
    while (fgets(line, sizeof(line), fp)) {
        size_t len = strlen(line);
        if (len < 67 || line[len-1] != '\n') break;
        if (line[0] == '#') {
            line[len-1] = 0;
            if (out->count && !strncmp(line, "# ", 2) &&
                !strcmp(line+2, g_checksum_get_string(sum)) && fgetc(fp) == EOF &&
                !ferror(fp)) rc = 0;
            break;
        }
        g_checksum_update(sum, (unsigned char *)line, len);
        line[len-1] = 0;
        char *path = line + 66;
        if (line[64] != ' ' || line[65] != ' ' || !valid_path(path)) break;
        line[64] = 0;
        if (out->count == SAVE_COUNT || (names += strlen(path)+1) > PATH_BUDGET) break;
        int src = input_file(dir, path);
        if (src < 0) break;
        struct save_entry *e = append(out, path);
        int err = stream(src, -1, e->digest, &e->bytes);
        close(src);
        if (err || strcmp(line, e->digest)) break;
    }
    fclose(fp);
    if (!rc) {
        qsort(out->items, out->count, sizeof(*out->items), order);
        for (int i = 1; i < out->count; i++)
            if (!order(&out->items[i-1], &out->items[i])) rc = -EBADMSG;
    }
    if (rc) save_free(out);
    return rc;
}

static int open_session(int base, const char *session)
{
    if (!valid_session(session)) return -EINVAL;
    int dir = child(base, BACKUPS, false);
    if (dir < 0) return dir;
    int result = child(dir, session, false);
    close(dir);
    return result;
}

int save_verify(const char *mount, const char *session, struct save_list *out)
{
    int root = sd_root(mount);
    if (root < 0) return root;
    int dir = open_session(root, session);
    close(root);
    if (dir < 0) return dir;
    int rc = verify(dir, MANIFEST, out);
    close(dir);
    return rc;
}

static int newest(const void *a, const void *b)
{
    const struct save_entry *left = a, *right = b;
    const char *s = strchr(left->path, '-')+1, *t = strchr(right->path, '-')+1;
    if ((strlen(s) == 6) != (strlen(t) == 6)) return strlen(s) == 6 ? 1 : -1;
    return strcmp(t, s);
}

int save_sessions(const char *mount, struct save_list *out)
{
    int root = sd_root(mount);
    if (root < 0) return root;
    int fd = child(root, BACKUPS, false);
    close(root);
    if (fd < 0) return fd == -ENOENT ? 0 : fd;
    DIR *dir = fdopendir(fd);
    if (!dir) { int rc = -errno; close(fd); return rc; }
    int rc = 0;
    for (;;) {
        errno = 0;
        struct dirent *de = readdir(dir);
        if (!de) { rc = -errno; break; }
        const char *name = de->d_name;
        if (!valid_session(name)) continue;
        int sub = child(fd, name, false);
        if (sub < 0) continue;
        struct stat st;
        bool published = !fstatat(sub, MANIFEST, &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode);
        close(sub);
        if (!published && !(g_str_has_prefix(name, "Session-") && strlen(name) == 14)) continue;
        if (out->count == SAVE_COUNT) { rc = -E2BIG; break; }
        append(out, name);
    }
    closedir(dir);
    if (rc) save_free(out);
    else if (out->count) qsort(out->items, out->count, sizeof(*out->items), newest);
    return rc;
}

static int collect(int parent, const char *rel, int depth, struct save_list *files, size_t *budget)
{
    int fd = dup(parent);
    if (fd < 0) return -errno;
    DIR *dir = fdopendir(fd);
    if (!dir) { int rc = -errno; close(fd); return rc; }
    int rc = 0;
    while (!rc) {
        errno = 0;
        struct dirent *de = readdir(dir);
        if (!de) { rc = -errno; break; }
        const char *name = de->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..") || g_str_has_prefix(name, "._")) continue;
        if (!depth && (!g_ascii_strcasecmp(name, BACKUPS) ||
                       !g_ascii_strcasecmp(name, "System Volume Information"))) continue;
        struct stat st;
        if (fstatat(parent, name, &st, AT_SYMLINK_NOFOLLOW)) { rc = -errno; break; }
        if (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode)) continue;
        char path[SAVE_PATH];
        int n = snprintf(path, sizeof(path), "%s%s%s", rel, depth ? "/" : "", name);
        if (n < 0) { rc = -EINVAL; break; }
        if (S_ISREG(st.st_mode) && !is_save(path, name)) continue;
        if (n >= SAVE_PATH || !component(name)) { rc = -EINVAL; break; }
        if (S_ISDIR(st.st_mode)) {
            if (depth == MAX_DEPTH) { rc = -E2BIG; break; }
            int next = child(parent, name, false);
            if (next < 0) { rc = next; break; }
            rc = collect(next, path, depth+1, files, budget);
            close(next);
        } else {
            if (files->count == SAVE_COUNT || (size_t)n+1 > *budget) { rc = -E2BIG; break; }
            *budget -= (size_t)n+1;
            append(files, path);
        }
    }
    closedir(dir);
    return rc;
}

static int snapshot(int root, struct save_list *files, bool undo, char session[SAVE_NAME])
{
    int backups = child(root, BACKUPS, true);
    if (backups < 0) return backups;
    char stamp[16] = "19700101-000000";
    time_t now = time(NULL);
    struct tm tm;
    if (localtime_r(&now, &tm)) strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm);
    /* The boot clock can repeat. mkdirat reserves the entire namespace. */
    char name[SAVE_NAME];
    snprintf(name, sizeof(name), "%s-%s-%08x", undo ? "Undo" : "Session", stamp, g_random_int());
    if (mkdirat(backups, name, 0700) || fsync(backups)) {
        int rc = -errno;
        close(backups);
        return rc;
    }
    int dir = child(backups, name, false);
    close(backups);
    if (dir < 0) return dir;
    int fd = openat(dir, PENDING, CREATE_FLAGS, 0600);
    if (fd < 0) { int rc = -errno; close(dir); return rc; }
    FILE *fp = fdopen(fd, "w");
    if (!fp) { int rc = -errno; close(fd); close(dir); return rc; }
    g_autoptr(GChecksum) sum = g_checksum_new(G_CHECKSUM_SHA256);
    int rc = 0, copied = 0;
    for (int i = 0; !rc && i < files->count; i++) {
        struct save_entry *e = &files->items[i];
        int src = input_file(root, e->path);
        if (src < 0) { rc = src; break; }
        int dest = parent_of(dir, e->path, true);
        if (dest < 0) { rc = dest; close(src); break; }
        rc = copy_file(src, dest, leaf(e->path), e->digest, false);
        if (!rc && fsync(dest)) {
            rc = -errno;
            unlinkat(dest, leaf(e->path), 0);
        }
        close(dest);
        close(src);
        if (rc) break;
        copied++;
        char line[SAVE_PATH + 68];
        int n = snprintf(line, sizeof(line), "%s  %s\n", e->digest, e->path);
        g_checksum_update(sum, (unsigned char *)line, n);
        if (fputs(line, fp) == EOF) rc = -EIO;
    }
    if (!rc && (fprintf(fp, "# %s\n", g_checksum_get_string(sum)) < 0 ||
                fflush(fp) || fsync(fd))) rc = -EIO;
    if (fclose(fp) && !rc) rc = -errno;
    struct save_list checked = {0};
    if (!rc) rc = verify(dir, PENDING, &checked);
    save_free(&checked);
    if (!rc && renameat(dir, PENDING, dir, MANIFEST)) rc = -errno;
    if (rc) {
        /* A failed write must not consume the remaining free space. */
        for (int i = 0; i < copied; i++) {
            const char *path = files->items[i].path;
            int parent = parent_of(dir, path, false);
            if (parent >= 0) { unlinkat(parent, leaf(path), 0); close(parent); }
        }
        unlinkat(dir, PENDING, 0);
    } else if (fsync(dir)) rc = -errno;
    else strcpy(session, name);
    close(dir);
    return rc;
}

int save_create(const char *mount, char session[SAVE_NAME])
{
    session[0] = 0;
    int root = sd_root(mount);
    if (root < 0) return root;
    struct save_list paths = {0};
    size_t budget = PATH_BUDGET;
    int rc = collect(root, "", 0, &paths, &budget);
    if (!rc && paths.count) rc = snapshot(root, &paths, false, session);
    if (!rc) rc = paths.count;
    save_free(&paths);
    close(root);
    return rc;
}

/* Validate the on-disk manifest again immediately before replacing one save.
 * An existing destination is preserved as a verified one-file Undo snapshot. */
int save_restore(const char *mount, const char *session, const struct save_entry *item,
                 char undo[SAVE_NAME])
{
    undo[0] = 0;
    if (!item || !valid_path(item->path)) return -EINVAL;
    int root = sd_root(mount);
    if (root < 0) return root;
    int dir = open_session(root, session);
    if (dir < 0) { close(root); return dir; }
    struct save_list checked = {0};
    int rc = verify(dir, MANIFEST, &checked);
    if (!rc) {
        rc = -EBADMSG;
        for (int i = 0; i < checked.count; i++)
            if (!strcmp(item->path, checked.items[i].path) &&
                !strcmp(item->digest, checked.items[i].digest)) { rc = 0; break; }
    }
    save_free(&checked);
    int src = -1, dest = -1;
    if (!rc && (src = input_file(dir, item->path)) < 0) rc = src;
    if (!rc && (dest = parent_of(root, item->path, true)) < 0) rc = dest;
    const char *name = leaf(item->path);
    struct stat original;
    bool existed = false;
    if (!rc) {
        existed = !fstatat(dest, name, &original, AT_SYMLINK_NOFOLLOW);
        if (!existed && errno != ENOENT) rc = -errno;
        if (existed && !S_ISREG(original.st_mode)) rc = -EINVAL;
        else if (existed) {
            struct save_entry entry = {.path=item->path};
            struct save_list one = {.items=&entry, .count=1};
            rc = snapshot(root, &one, true, undo);
        }
    }
    if (!rc) {
        char tmp[32], digest[65];
        snprintf(tmp, sizeof(tmp), ".wb-save-%08x.tmp", g_random_int());
        rc = copy_file(src, dest, tmp, digest, true);
        if (!rc) {
            /* Do not overwrite a newer file if another writer raced the backup. */
            struct stat current;
            bool present = !fstatat(dest, name, &current, AT_SYMLINK_NOFOLLOW);
            int stat_error = errno;
            if (strcmp(digest, item->digest)) rc = -EBADMSG;
            else if (present != existed || (!present && stat_error != ENOENT) ||
                     (present && (current.st_ino != original.st_ino ||
                                  current.st_size != original.st_size ||
                                  current.st_mtim.tv_sec != original.st_mtim.tv_sec ||
                                  current.st_mtim.tv_nsec != original.st_mtim.tv_nsec))) rc = -EBUSY;
            else if (renameat(dest, tmp, dest, name)) rc = -errno;
            if (rc) unlinkat(dest, tmp, 0);
            else if (fsync(dest)) rc = -errno;
        }
    }
    if (dest >= 0) close(dest);
    if (src >= 0) close(src);
    close(dir);
    close(root);
    return rc;
}
