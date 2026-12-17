/* Keep settings and captures on removable storage, never in the boot environment. */
#define _POSIX_C_SOURCE 200809L
#include "wb.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef WB_MOUNT
#define WB_MOUNT "/mnt"
#endif
#define GAMES_FLAG "games-first"
#define DIR_FLAGS (O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW)
#define NEW_FILE (O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC)

/* Pin each directory while descending. The share helper unmounts /mnt for USB. */
static int storage(bool logs, bool create)
{
    static const char *const parts[] = { "FunKey", "workbench", "logs" };
    int fd = open(WB_MOUNT, DIR_FLAGS);
    if (fd < 0) return -errno;
    int error;
    struct stat root, mount;
    if (stat("/", &root) || fstat(fd, &mount)) goto fail;
    if (root.st_dev == mount.st_dev) {
        close(fd);
        return -ENODEV;
    }
    for (int i = 0; i < (logs ? 3 : 2); i++) {
        if (create && mkdirat(fd, parts[i], 0755) && errno != EEXIST) goto fail;
        int next = openat(fd, parts[i], DIR_FLAGS);
        if (next < 0) goto fail;
        close(fd);
        fd = next;
    }
    return fd;
fail:
    error = errno;
    close(fd);
    return -error;
}

const char *wb_library_directory(void)
{
    int fd = storage(false, true);
    if (fd < 0) return NULL;
    close(fd);
    static char dir[512];
    int n = snprintf(dir, sizeof(dir), "%s/FunKey/workbench", WB_MOUNT);
    return n > 0 && (size_t)n < sizeof(dir) ? dir : NULL;
}

bool wb_games_enabled(void)
{
    int dir = storage(false, false);
    if (dir < 0) return false;
    struct stat st;
    bool set = !fstatat(dir, GAMES_FLAG, &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode);
    close(dir);
    return set;
}

int wb_games_first(bool enabled)
{
    int dir = storage(false, enabled);
    if (dir < 0) return !enabled && dir == -ENOENT ? 0 : dir;
    int rc = 0;
    struct stat st;
    if (!fstatat(dir, GAMES_FLAG, &st, AT_SYMLINK_NOFOLLOW)) {
        if (!S_ISREG(st.st_mode)) rc = -EINVAL;
        else if (!enabled && unlinkat(dir, GAMES_FLAG, 0)) rc = -errno;
    } else if (errno != ENOENT) {
        rc = -errno;
    } else if (enabled) {
        int fd = openat(dir, GAMES_FLAG, NEW_FILE, 0644);
        if (fd < 0 || close(fd)) rc = -errno;
    }
    if (!rc && fsync(dir)) rc = -errno;
    close(dir);
    return rc;
}

int wb_save_log(const char *prefix, const char *data, size_t len)
{
    if (!prefix || !data || !len) return -EINVAL;
    const char *suffix;
    if (!strcmp(prefix, "can")) suffix = "can.txt";
    else if (!strcmp(prefix, "serial")) suffix = "serial.bin";
    else return -EINVAL;

    int dir = storage(true, true);
    if (dir < 0) return dir;
    char stamp[16], name[WB_COLS];
    time_t now = time(NULL);
    struct tm tm;
    if (!localtime_r(&now, &tm) || !strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &tm))
        strcpy(stamp, "19700101-000000");
    /* The board may start with the same RTC value on successive boots. */
    int fd = -1;
    for (int i = 0; i < 1000; i++) {
        snprintf(name, sizeof(name), "%s-%03d-%s", stamp, i, suffix);
        fd = openat(dir, name, NEW_FILE, 0644);
        if (fd >= 0 || errno != EEXIST) break;
    }
    int rc = 0;
    if (fd < 0) {
        rc = -errno;
    } else {
        while (len) {
            ssize_t n = write(fd, data, len);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) {
                rc = n ? -errno : -EIO;
                break;
            }
            data += n;
            len -= (size_t)n;
        }
        if (!rc && fsync(fd)) rc = -errno;
        if (close(fd) && !rc) rc = -errno;
        if (rc) unlinkat(dir, name, 0);
        else if (fsync(dir)) rc = -errno;
    }
    close(dir);
    return rc;
}

static bool is_log(const char *name)
{
    for (int i = 0; i < 20; i++) {
        if (i == 8 || i == 15 || i == 19) {
            if (name[i] != '-') return false;
        } else if (name[i] < '0' || name[i] > '9') return false;
    }
    return !strcmp(name + 20, "can.txt") || !strcmp(name + 20, "serial.bin");
}

/* Retain only the newest cap names even on a card with many captures. */
int wb_logs(char lines[][WB_COLS], int cap)
{
    if (cap <= 0) return 0;
    int fd = storage(true, false);
    if (fd < 0) return fd == -ENOENT ? 0 : fd;
    DIR *dir = fdopendir(fd);
    if (!dir) {
        int rc = -errno;
        close(fd);
        return rc;
    }
    int n = 0;
    for (;;) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) {
            if (errno) n = -errno;
            break;
        }
        const char *name = entry->d_name;
        if (!is_log(name) || (n == cap && strcmp(name, lines[n - 1]) <= 0)) continue;
        struct stat st;
        if (fstatat(fd, name, &st, AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode)) continue;
        int i = n < cap ? n++ : n - 1;
        while (i && strcmp(name, lines[i - 1]) > 0) {
            strcpy(lines[i], lines[i - 1]);
            i--;
        }
        strcpy(lines[i], name);
    }
    closedir(dir);
    return n;
}

int wb_read_log(const char *name, char lines[][WB_COLS], int cap)
{
    if (!name || !is_log(name)) return -EINVAL;
    bool serial = name[20] == 's';
    int dir = storage(true, false);
    if (dir < 0) return dir;
    int fd = openat(dir, name, O_RDONLY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW);
    int rc = fd < 0 ? -errno : 0;
    close(dir);
    if (rc) return rc;
    struct stat st;
    if (fstat(fd, &st)) rc = -errno;
    else if (!S_ISREG(st.st_mode)) rc = -EINVAL;
    FILE *f = rc ? NULL : fdopen(fd, "rb");
    if (!f) {
        if (!rc) rc = -errno;
        close(fd);
        return rc;
    }
    int n = 0;
    while (n < cap) {
        if (serial) {
            unsigned char bytes[WB_BYTES_PER_ROW];
            size_t count = fread(bytes, 1, sizeof(bytes), f);
            if (!count) break;
            int pos = snprintf(lines[n], WB_COLS, "%06X ", (unsigned)n * WB_BYTES_PER_ROW);
            for (size_t i = 0; i < count; i++)
                pos += snprintf(lines[n] + pos, WB_COLS - pos, " %02X", bytes[i]);
        } else {
            char row[WB_COLS];
            if (!fgets(row, sizeof(row), f)) break;
            row[strcspn(row, "\r\n")] = '\0';
            for (char *p = row; *p; p++)
                if (*p < ' ' || *p > '~') *p = '.';
            /* Drop the hours, as in the live monitor, to fit an eight-byte frame. */
            const char *text = strlen(row) > 44 && row[2] == ':' ? row + 3 : row;
            snprintf(lines[n], WB_COLS, "%.44s", text);
        }
        n++;
    }
    if (ferror(f)) n = -EIO;
    fclose(f);
    return n;
}

int wb_battery(void)
{
    DIR *dir = opendir("/sys/class/power_supply");
    if (!dir) return -1;
    int percent = -1;
    struct dirent *entry;
    while ((entry = readdir(dir))) {
        if (entry->d_name[0] == '.') continue;
        char path[320], type[32];
        snprintf(path, sizeof(path), "/sys/class/power_supply/%s/type", entry->d_name);
        FILE *f = fopen(path, "r");
        if (!f) continue;
        bool battery = fscanf(f, "%31s", type) == 1 && !strcmp(type, "Battery");
        fclose(f);
        if (!battery) continue;
        snprintf(path, sizeof(path), "/sys/class/power_supply/%s/capacity", entry->d_name);
        f = fopen(path, "r");
        if (!f) continue;
        int value;
        if (fscanf(f, "%d", &value) == 1 && value >= 0 && value <= 100) percent = value;
        fclose(f);
        if (percent >= 0) break;
    }
    closedir(dir);
    return percent;
}

#include "controls.h"
#define CONTROLS_FILE "controls-v1"

/* One digit per field. Reject incomplete writes, extra bytes and unknown
 * action IDs. The shared SD partition can be edited by the USB host. */
static bool valid_controls(const struct controls *c)
{
    for (int i = 0; i < GESTURES; ++i)
        if ((unsigned)c->binding[i] >= ACTIONS) return false;
    return (unsigned)c->enabled <= 1 && (unsigned)c->move < TONES &&
           (unsigned)c->open < TONES && (unsigned)c->level <= 5;
}

int controls_load(struct controls *c)
{
    *c = DEFAULT_CONTROLS;
    int dir = storage(false, false);
    if (dir == -ENOENT) return 0;
    c->enabled = 0;
    if (dir < 0) return dir;
    int fd = openat(dir, CONTROLS_FILE, O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    int error = errno;
    close(dir);
    if (fd < 0) {
        if (error != ENOENT) return -error;
        *c = DEFAULT_CONTROLS;
        return 0;
    }
    struct stat st;
    char data[10];
    ssize_t n = fstat(fd, &st) || !S_ISREG(st.st_mode) ? -1 : read(fd, data, sizeof(data));
    close(fd);
    if (n != 9 || data[8] != '\n') return -EINVAL;
    for (int i = 0; i < 8; ++i) data[i] -= '0';
    struct controls tmp = {data[0], {data[1],data[2],data[3],data[4]}, data[5],data[6],data[7]};
    if (!valid_controls(&tmp)) return -EINVAL;
    *c = tmp;
    return 0;
}

int controls_save(const struct controls *c)
{
    if (!valid_controls(c)) return -EINVAL;
    int dir = storage(false, true);
    if (dir < 0) return dir;
    char data[10], tmp[48];
    snprintf(data, sizeof(data), "%d%d%d%d%d%d%d%d\n", c->enabled,
             c->binding[0],c->binding[1],c->binding[2],c->binding[3],c->move,c->open,c->level);
    snprintf(tmp, sizeof(tmp), ".controls-%ld.tmp", (long)getpid());
    int fd = openat(dir, tmp, NEW_FILE, 0644);
    int rc = 0;
    if (fd < 0) rc = -errno;
    else {
        if (write(fd, data, 9) != 9) rc = -EIO;
        if (!rc && fsync(fd)) rc = -errno;
        if (close(fd) && !rc) rc = -errno;
        if (!rc && renameat(dir, tmp, dir, CONTROLS_FILE)) rc = -errno;
        if (rc) unlinkat(dir, tmp, 0);
        else if (fsync(dir)) rc = -errno;
    }
    close(dir);
    return rc;
}
