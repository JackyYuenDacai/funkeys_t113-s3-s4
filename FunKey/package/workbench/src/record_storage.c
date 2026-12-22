/* One append-only capture at a time. No row crosses a segment boundary.
 * The bounded write buffer keeps the UI from making one syscall per frame. */
#define _POSIX_C_SOURCE 200809L
#include "record_storage.h"
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <io.h>
#define sync_file _commit
#define close_file _close
#define write_file _write
#else
#include <sys/statvfs.h>
#include <unistd.h>
#define sync_file fsync
#define close_file close
#define write_file write
#endif

enum { DEFAULT_LIMIT = 2 * 1024 * 1024, MAX_ROW = 4096 };
static struct {
    int dir, fd, error;
    unsigned session, part;
    size_t limit, size, used, header_len;
    char stamp[16], name[35], header[256], buffer[16384];
} writer = {.dir = -1, .fd = -1};

const char *record_storage_name(void) { return writer.name; }
unsigned record_storage_parts(void) { return writer.part; }

#ifdef _WIN32
static int mock_directory(bool create)
{
    char path[] = RECORD_LOGS;
    for (char *p = path; ; ++p) {
        if (*p && *p != '/') continue;
        bool last = !*p;
        *p = 0;
        if (create && _mkdir(path) && errno != EEXIST) return -errno;
        DWORD attrs = GetFileAttributesA(path);
        if (attrs == INVALID_FILE_ATTRIBUTES) return -ENOENT;
        if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) || (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
            return -ENOTDIR;
        if (last) return 0;
        *p = '/';
    }
}

int record_storage_check_dir(void) { return mock_directory(false); }
#endif

static int open_directory(void)
{
#ifdef _WIN32
    return mock_directory(true);
#elif defined(WB_PC)
    /* The Linux headless simulator uses the same relative mock card. */
    const char *parts[] = {"mock-sd", "mnt", "FunKey", "workbench", "logs"};
    const int flags = O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
    int fd = open(".", flags);
    if (fd < 0) return -errno;
    for (size_t i = 0; i < sizeof(parts) / sizeof(*parts); ++i) {
        int next = -1;
        if (!mkdirat(fd, parts[i], 0755) || errno == EEXIST)
            next = openat(fd, parts[i], flags);
        int error = errno;
        close(fd);
        if (next < 0) return -error;
        fd = next;
    }
    return fd;
#else
    return wb_open_log_directory();
#endif
}

static int new_file(const char *name)
{
#ifdef _WIN32
    int rc = record_storage_check_dir();
    if (rc) return rc;
    char path[sizeof(RECORD_LOGS) + sizeof(writer.name)];
    snprintf(path, sizeof(path), "%s/%s", RECORD_LOGS, name);
    int fd = _open(path, _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY | _O_NOINHERIT,
                   _S_IREAD | _S_IWRITE);
#else
    int fd = openat(writer.dir, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0644);
#endif
    return fd < 0 ? -errno : fd;
}

static int write_all(const char *p, size_t size)
{
    while (size) {
        /* Both the header and the write buffer fit the Win32 count type. */
        int n = (int)write_file(writer.fd, p, (unsigned)size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return n ? -errno : -EIO;
        p += n;
        size -= (size_t)n;
    }
    return 0;
}

static int start_part(void)
{
    if (writer.part == 999999) return -EFBIG;
#ifndef _WIN32
    /* Leave room for settings and save files on an unattended handheld.
     * Check at rotation, not on every incoming frame. */
    struct statvfs space;
    if (fstatvfs(writer.dir, &space)) return -errno;
    uint64_t block = space.f_frsize ? space.f_frsize : space.f_bsize;
    if ((uint64_t)space.f_bavail * block < (uint64_t)writer.limit + 1024 * 1024)
        return -ENOSPC;
#endif
    char name[sizeof(writer.name)];
    for (;;) {
        int n = snprintf(name, sizeof(name), "%s-%03u-rec-%06u.csv",
                         writer.stamp, writer.session, writer.part + 1);
        if (n != (int)sizeof(name) - 1) return -EINVAL;
        int fd = new_file(name);
        /* A boot with an unset RTC may reuse a previous start timestamp. */
        if (fd == -EEXIST && !writer.part && writer.session < 999) {
            ++writer.session;
            continue;
        }
        if (fd < 0) return fd;
        writer.fd = fd;
        break;
    }
    memcpy(writer.name, name, sizeof(name));
    ++writer.part;
    writer.size = writer.header_len;
    return write_all(writer.header, writer.header_len);
}

/* Drain to the OS periodically. Sync to media only at rotation and stop.
 * A short write followed by an error must never replay a partial buffer. */
int record_storage_flush(void)
{
    if (writer.error) return writer.error;
    if (writer.fd < 0) return -EBADF;
    writer.error = write_all(writer.buffer, writer.used);
    writer.used = 0;
    return writer.error;
}

static int finish_part(void)
{
    if (writer.fd < 0) return writer.error;
    int rc = record_storage_flush();
    if (sync_file(writer.fd) && !rc) rc = -errno;
    if (close_file(writer.fd) && !rc) rc = -errno;
    writer.fd = -1;
#ifndef _WIN32
    if (fsync(writer.dir) && !rc) rc = -errno;
#endif
    return rc;
}

int record_storage_close(void)
{
    if (writer.dir < 0) return 0;
    int rc = finish_part();
#ifndef _WIN32
    if (close(writer.dir) && !rc) rc = -errno;
#endif
    writer.dir = -1;
    return rc;
}

int record_storage_open(const char *csv_header, size_t rotate_bytes)
{
    if (writer.dir >= 0) return -EBUSY;
    size_t len = csv_header ? strlen(csv_header) : 0;
    if (!len || len >= sizeof(writer.header) || csv_header[len - 1] != '\n') return -EINVAL;
    if (rotate_bytes && rotate_bytes <= len) return -EINVAL;
    int dir = open_directory();
    if (dir < 0) return dir;
    writer.dir = dir;
    writer.session = writer.part = 0;
    writer.used = 0;
    writer.error = 0;
    writer.limit = rotate_bytes ? rotate_bytes : DEFAULT_LIMIT;
    writer.header_len = len;
    memcpy(writer.header, csv_header, len);
    time_t now = time(NULL);
    struct tm *local = localtime(&now);
    if (!local || !strftime(writer.stamp, sizeof(writer.stamp), "%Y%m%d-%H%M%S", local))
        strcpy(writer.stamp, "19700101-000000");
    writer.error = start_part();
    if (writer.error) record_storage_close();
    return writer.error;
}

int record_storage_write(const char *row, size_t len)
{
    if (writer.error) return writer.error;
    if (writer.fd < 0) return -EBADF;
    if (!row || !len) return -EINVAL;
    if (len > MAX_ROW || len > writer.limit - writer.header_len) return -EFBIG;
    if (row[len - 1] != '\n') return -EINVAL;
    if (len > writer.limit - writer.size) {
        writer.error = finish_part();
        if (!writer.error) writer.error = start_part();
        if (writer.error) return writer.error;
    }
    if (len > sizeof(writer.buffer) - writer.used && record_storage_flush())
        return writer.error;
    memcpy(writer.buffer + writer.used, row, len);
    writer.used += len;
    writer.size += len;
    return 0;
}
