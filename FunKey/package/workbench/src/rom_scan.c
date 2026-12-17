/* Index one system at a time. No ROM contents are opened by the scanner. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "rom_scan.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

enum { MAX_DEPTH = 16, MAX_FILES = 16384, MAX_BYTES = 1024 * 1024 };

struct scan {
    struct rom_list *list;
    int system;
    bool (*accept)(int, const char *);
    size_t capacity, bytes;
    char path[ROM_PATH_MAX];
    bool full;
#ifdef _WIN32
    wchar_t *root;
    size_t root_len;
#endif
};

void rom_free(struct rom_list *list)
{
    if (!list) return;
    for (size_t i = 0; i < list->count; ++i) free(list->paths[i]);
    free(list->paths);
    *list = (struct rom_list){0};
}

static int fold(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
}

static int compare(const char *a, const char *b)
{
    while (*a && fold(*a) == fold(*b)) {
        ++a;
        ++b;
    }
    return fold(*a) - fold(*b);
}

static const char *leaf(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static int order(const void *a, const void *b)
{
    const char *left = *(char *const *)a, *right = *(char *const *)b;
    int diff = compare(leaf(left), leaf(right));
    if (!diff) diff = compare(left, right);
    return diff ? diff : strcmp(left, right);
}

static bool ignored(const char *dir)
{
    static const char *const skip[] = {
        "art", "artwork", "bios", "boxart", "cores", "covers", "images",
        "media", "medium_artwork", "saves", "screenshots", "snapshots",
        "states", "system_artwork", "thumbnails", "videos"
    };
    for (size_t i = 0; i < sizeof(skip) / sizeof(skip[0]); ++i)
        if (!compare(dir, skip[i])) return true;
    return false;
}

static int append(struct scan *s, size_t bytes)
{
    struct rom_list *out = s->list;
    if (out->count == MAX_FILES || bytes > MAX_BYTES - s->bytes) {
        out->truncated = s->full = true;
        return 0;
    }
    if (out->count == s->capacity) {
        size_t n = s->capacity ? 2 * s->capacity : 32;
        char **p = realloc(out->paths, n * sizeof(*p));
        if (!p) return -ENOMEM;
        out->paths = p;
        s->capacity = n;
    }
    char *p = malloc(bytes);
    if (!p) return -ENOMEM;
    memcpy(p, s->path, bytes);
    out->paths[out->count++] = p;
    s->bytes += bytes;
    return 0;
}

static int walk(struct scan *s, int parent, const char *dir, int depth);

static int entry(struct scan *s, int parent, const char *name, bool folder, int depth)
{
    if (name[0] == '.' || (folder ? ignored(name) : !s->accept(s->system, name))) return 0;
    size_t base = strlen(s->path), pos = base + (base != 0), bytes = strlen(name) + 1;
    if (pos + bytes > sizeof(s->path) || (folder && depth >= MAX_DEPTH) ||
        strpbrk(name, "\\\r\n\t")) {
        s->list->truncated = true;
        return 0;
    }
    if (base) s->path[base] = '/';
    memcpy(s->path + pos, name, bytes);
    int rc = folder ? walk(s, parent, name, depth + 1) : append(s, pos + bytes);
    s->path[base] = 0;
    if (rc < 0 && rc != -ENOMEM) {
        s->list->truncated = true;
        return 0;
    }
    return rc;
}

#ifdef _WIN32
/* Use the Unicode API for the PC build, even on non-UTF-8 Windows systems. */
static int win_error(void)
{
    switch (GetLastError()) {
    case ERROR_FILE_NOT_FOUND: case ERROR_PATH_NOT_FOUND: return -ENOENT;
    case ERROR_ACCESS_DENIED: return -EACCES;
    case ERROR_FILENAME_EXCED_RANGE: return -ENAMETOOLONG;
    default: return -EIO;
    }
}

static int walk(struct scan *s, int parent, const char *dir, int depth)
{
    (void)parent;
    (void)dir;
    wchar_t *tail = s->root + s->root_len;
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s->path, -1, tail, ROM_PATH_MAX);
    if (!n) return -EINVAL;
    for (int i = 0; i < n; i++) if (tail[i] == L'/') tail[i] = L'\\';
    --n; /* terminating NUL */
    if (n) tail[n++] = L'\\';
    tail[n++] = L'*';
    tail[n] = 0;
    WIN32_FIND_DATAW data;
    HANDLE handle = FindFirstFileW(s->root, &data);
    if (handle == INVALID_HANDLE_VALUE)
        return GetLastError() == ERROR_FILE_NOT_FOUND ? 0 : win_error();
    int rc = 0;
    do {
        if (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM |
                                     FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        char name[ROM_PATH_MAX];
        if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, data.cFileName, -1,
                                 name, sizeof(name), NULL, NULL)) {
            s->list->truncated = true;
            continue;
        }
        rc = entry(s, 0, name, (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, depth);
        if (rc || s->full) break;
    } while (FindNextFileW(handle, &data));
    if (!rc && !s->full && GetLastError() != ERROR_NO_MORE_FILES) rc = win_error();
    FindClose(handle);
    return rc;
}

static int scan_root(struct scan *s, const char *root)
{
    int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, root, -1, NULL, 0);
    if (!count || count > 32767) return -EINVAL;
    wchar_t *input = malloc((size_t)count * sizeof(wchar_t));
    if (!input) return -ENOMEM;
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, root, -1, input, count);
    for (int i = 0; i < count; i++) if (input[i] == L'/') input[i] = L'\\';
    /* Normalize relative roots first so long subdirectories can be accessed
     * with Windows extended-length paths independent of the host registry. */
    DWORD size = GetFullPathNameW(input, 0, NULL, NULL);
    if (!size || size > 32767 - ROM_PATH_MAX - 8) {
        free(input);
        return -ENAMETOOLONG;
    }
    s->root = malloc((size + ROM_PATH_MAX + 10) * sizeof(wchar_t));
    if (!s->root) {
        free(input);
        return -ENOMEM;
    }
    wchar_t *path = s->root + 8;
    DWORD len = GetFullPathNameW(input, size, path, NULL);
    free(input);
    if (!len || len >= size) {
        free(s->root);
        return -ENAMETOOLONG;
    }
    if (!wcsncmp(path, L"\\\\?\\", 4)) {
        memmove(s->root, path, (len + 1) * sizeof(*path));
    } else if (!wcsncmp(path, L"\\\\", 2)) {
        memcpy(s->root, L"\\\\?\\UNC\\", 8 * sizeof(*path));
        memmove(s->root + 8, path + 2, (len - 1) * sizeof(*path));
    } else {
        memcpy(s->root, L"\\\\?\\", 4 * sizeof(*path));
        memmove(s->root + 4, path, (len + 1) * sizeof(*path));
    }
    DWORD attrs = GetFileAttributesW(s->root);
    int rc;
    if (attrs == INVALID_FILE_ATTRIBUTES) rc = win_error();
    else if (!(attrs & FILE_ATTRIBUTE_DIRECTORY) || attrs & FILE_ATTRIBUTE_REPARSE_POINT)
        rc = -ENOTDIR;
    else {
        s->root_len = wcslen(s->root);
        if (s->root[s->root_len - 1] != L'\\') s->root[s->root_len++] = L'\\';
        rc = walk(s, 0, NULL, 0);
    }
    free(s->root);
    return rc;
}
#else
static int walk(struct scan *s, int parent, const char *dir, int depth)
{
    int fd = openat(parent, dir, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_DIRECTORY);
    if (fd < 0) return -errno;
    DIR *stream = fdopendir(fd);
    if (!stream) {
        int rc = -errno;
        close(fd);
        return rc;
    }
    int rc = 0;
    while (!s->full && !rc) {
        errno = 0;
        struct dirent *e = readdir(stream);
        if (!e) {
            rc = -errno;
            break;
        }
        if (e->d_name[0] == '.') continue;
        struct stat st;
        if (fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW)) {
            s->list->truncated = true;
            continue;
        }
        if (S_ISDIR(st.st_mode) || S_ISREG(st.st_mode))
            rc = entry(s, fd, e->d_name, S_ISDIR(st.st_mode), depth);
    }
    closedir(stream);
    return rc;
}

static int scan_root(struct scan *s, const char *root)
{
    return walk(s, AT_FDCWD, root, 0);
}
#endif

int rom_scan(struct rom_list *list, const char *root, int system,
             bool (*accept)(int, const char *))
{
    if (!list) return -EINVAL;
    rom_free(list);
    if (!root || !*root || !accept) return -EINVAL;
    struct scan s = {.list = list, .system = system, .accept = accept};
    int rc = scan_root(&s, root);
    if (rc < 0) rom_free(list);
    else if (list->count > 1) qsort(list->paths, list->count, sizeof(char *), order);
    return rc;
}
