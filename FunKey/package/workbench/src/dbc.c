/* Bounded foreground import of classic CAN message and signal definitions. */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "dbc.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define strcasecmp _stricmp
#else
#include <dirent.h>
#include <fcntl.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifdef WB_PC
#define MOUNT "mock-sd/mnt"
#else
#define MOUNT "/mnt"
#endif
enum { MAX_DBC_BYTES = 1024 * 1024, MAX_LINE = 2048 };
static struct dbc_signal table[DBC_SIGNALS];
static int count;
static char error[64];

const char *dbc_error(void) { return error; }
int dbc_count(void) { return count; }
const struct dbc_signal *dbc_get(int i) { return i >= 0 && i < count ? &table[i] : NULL; }

static bool valid_name(const char *name)
{
    if (!name || !*name || *name == '.' || strpbrk(name, "/\\:*?\"<>|")) return false;
    size_t len = strlen(name);
    if (len <= 4 || len >= DBC_NAME || strcasecmp(name + len - 4, ".dbc")) return false;
    for (; *name; ++name) if ((unsigned char)*name < 32) return false;
    return true;
}

#ifdef _WIN32
#define FOLDER L"" MOUNT "/FunKey/workbench/dbc/"
static bool regular(DWORD attrs)
{
    return attrs != INVALID_FILE_ATTRIBUTES &&
           !(attrs & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE));
}

static FILE *open_dbc(const char *name)
{
    wchar_t path[DBC_NAME + 64] = FOLDER;
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name, -1,
                             path + wcslen(path), DBC_NAME) ||
        !regular(GetFileAttributesW(path))) return NULL;
    return _wfopen(path, L"rb");
}

static int list_files(char names[][DBC_NAME], int cap)
{
    WIN32_FIND_DATAW info;
    HANDLE dir = FindFirstFileW(FOLDER L"*.dbc", &info);
    if (dir == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        return e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND ? 0 : -1;
    }
    int n = 0;
    do {
        if (regular(info.dwFileAttributes) &&
            WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, info.cFileName, -1,
                                names[n], DBC_NAME, NULL, NULL) && valid_name(names[n])) n++;
    } while (n < cap && FindNextFileW(dir, &info));
    if (n < cap && GetLastError() != ERROR_NO_MORE_FILES) n = -1;
    FindClose(dir);
    return n;
}
#else
/* Keep file selection beneath the SD root even if a card contains links. */
static int folder(void)
{
    const char *names[] = {"FunKey", "workbench", "dbc"};
    int flags = O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC;
    int fd = open(MOUNT, flags);
    for (unsigned i = 0; fd >= 0 && i < sizeof(names)/sizeof(*names); ++i) {
        int next = openat(fd, names[i], flags);
        int e = errno;
        close(fd);
        errno = e;
        fd = next;
    }
    return fd;
}

static FILE *open_dbc(const char *name)
{
    int dir = folder();
    if (dir < 0) return NULL;
    int fd = openat(dir, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    close(dir);
    if (fd < 0) return NULL;
    struct stat st;
    FILE *file = !fstat(fd, &st) && S_ISREG(st.st_mode) ? fdopen(fd, "rb") : NULL;
    if (!file) close(fd);
    return file;
}

static int list_files(char names[][DBC_NAME], int cap)
{
    int fd = folder();
    if (fd < 0) return errno == ENOENT ? 0 : -1;
    DIR *dir = fdopendir(fd);
    if (!dir) { close(fd); return -1; }
    int n = 0;
    while (n < cap) {
        errno = 0;
        struct dirent *entry = readdir(dir);
        if (!entry) { if (errno) n = -1; break; }
        struct stat st;
        if (valid_name(entry->d_name) &&
            !fstatat(fd, entry->d_name, &st, AT_SYMLINK_NOFOLLOW) && S_ISREG(st.st_mode))
            strcpy(names[n++], entry->d_name);
    }
    closedir(dir);
    return n;
}
#endif

static int order(const void *a, const void *b) { return strcasecmp(a, b); }

int dbc_list(char names[][DBC_NAME], int cap)
{
    error[0] = 0;
    if (cap > DBC_FILES) cap = DBC_FILES;
    int n = names && cap > 0 ? list_files(names, cap) : -1;
    if (n <= 0) strcpy(error, n ? "Cannot read DBC directory" : "No .dbc files");
    else qsort(names, n, sizeof *names, order);
    return n;
}

static const char *skip(const char *p)
{
    while (isspace((unsigned char)*p)) ++p;
    return p;
}

static bool take(const char **text, char c)
{
    const char *p = skip(*text);
    if (*p != c) return false;
    *text = p + 1;
    return true;
}

static bool number(const char **text, unsigned *out)
{
    const char *p = skip(*text);
    if (!isdigit((unsigned char)*p)) return false;
    char *end;
    errno = 0;
    unsigned long n = strtoul(p, &end, 10);
    if (errno || n > UINT32_MAX) return false;
    *text = end;
    *out = (unsigned)n;
    return true;
}

static bool real_number(const char **text, double *out)
{
    char *end;
    errno = 0;
    double n = strtod(*text, &end);
    if (errno || end == *text || !isfinite(n)) return false;
    *text = end;
    *out = n;
    return true;
}

static bool identifier(const char **text, char *name, size_t cap)
{
    const char *p = skip(*text), *start = p;
    if (!isalpha((unsigned char)*p) && *p != '_') return false;
    while (isalnum((unsigned char)*p) || *p == '_') ++p;
    if (name) {
        size_t n = (size_t)(p - start);
        if (n >= cap) return false;
        memcpy(name, start, n);
        name[n] = 0;
    }
    *text = p;
    return true;
}

/* DBC start is the least significant bit for Intel and the most significant
 * bit for Motorola. Motorola continues from bit 0 of a byte to bit 7 of
 * the following byte. */
static unsigned next_bit(unsigned bit, bool little)
{
    if (little) return bit + 1;
    return bit % 8 ? bit - 1 : bit + 15;
}

static const char *message(const char *p, struct dbc_signal *m)
{
    unsigned raw;
    if (!number(&p, &raw) || !identifier(&p, NULL, 0) ||
        !take(&p, ':') || !number(&p, &m->dlc)) return "Invalid BO_ message";
    m->extended = (raw & 0x80000000u) != 0;
    m->id = raw & 0x7fffffffu;
    if (m->id > (m->extended ? 0x1fffffffu : 0x7ffu)) return "Invalid CAN ID";
    if (m->dlc > 8) return "Classic CAN only";
    return NULL;
}

static const char *signal_line(const char *p, struct dbc_signal s)
{
    if (!s.dlc) return "Signal without message data";
    if (count == DBC_SIGNALS) return "Too many signals";
    if (!identifier(&p, s.name, sizeof s.name)) return "Invalid signal name";
    if (!take(&p, ':')) return "Multiplexing unsupported";
    if (!number(&p, &s.start) || s.start >= 64 ||
        !take(&p, '|') || !number(&p, &s.bits) || !s.bits || s.bits > 64 ||
        !take(&p, '@')) return "Invalid signal bits";
    s.little = take(&p, '1');
    if (!s.little && !take(&p, '0')) return "Invalid byte order";
    s.is_signed = take(&p, '-');
    if (!s.is_signed && !take(&p, '+')) return "Invalid signal sign";
    unsigned bit = s.start;
    for (unsigned i = 0; i < s.bits; ++i) {
        if (bit >= s.dlc * 8) return "Signal exceeds message";
        bit = next_bit(bit, s.little);
    }
    if (!take(&p, '(') || !real_number(&p, &s.factor) || !s.factor ||
        !take(&p, ',') || !real_number(&p, &s.offset) || !take(&p, ')') ||
        !take(&p, '[') || !real_number(&p, &s.min) || !take(&p, '|') ||
        !real_number(&p, &s.max) || !take(&p, ']') || s.min > s.max)
        return "Invalid scale or limits";
    if (!take(&p, '"')) return "Missing unit";
    const char *end = strchr(p, '"');
    if (!end || (size_t)(end-p) >= sizeof s.unit) return "Invalid unit";
    memcpy(s.unit, p, (size_t)(end-p));
    for (int i = 0; i < count; ++i)
        if (table[i].id == s.id && table[i].extended == s.extended &&
            !strcmp(s.name, table[i].name)) return "Duplicate signal";
    table[count++] = s;
    return NULL;
}

static bool keyword(const char **text, const char *word)
{
    size_t n = strlen(word);
    if (strncmp(*text, word, n) || !isspace((unsigned char)(*text)[n])) return false;
    *text = skip(*text + n);
    return true;
}

static const char *parse(const char *line, struct dbc_signal *m)
{
    const char *p = skip(line);
    if (keyword(&p, "BO_")) return message(p, m);
    if (keyword(&p, "SG_")) return signal_line(p, *m);
    /* Bare keywords can appear in NS_ symbol declarations. */
    if (keyword(&p, "SG_MUL_VAL_") && *p) return "Multiplexing unsupported";
    if (keyword(&p, "SIG_VALTYPE_") && *p) {
        unsigned id, type;
        if (!number(&p, &id) || !identifier(&p, NULL, 0) || !take(&p, ':') ||
            !number(&p, &type) || type || !take(&p, ';')) return "Integer signals only";
    }
    return NULL;
}

int dbc_load(const char *basename)
{
    count = 0;
    error[0] = 0;
    FILE *fp = valid_name(basename) ? open_dbc(basename) : NULL;
    if (!fp) { strcpy(error, "Cannot open DBC file"); return -1; }
    struct dbc_signal m = {0};
    char line[MAX_LINE+1];
    const char *issue = NULL;
    int bytes = 0, row = 1, len = 0;
    for (;;) {
        int c = fgetc(fp);
        if (c != EOF && ++bytes > MAX_DBC_BYTES) { issue = "DBC exceeds 1 MiB"; break; }
        if (!c) { issue = "Binary data in DBC"; break; }
        if (c == '\n' || c == EOF) {
            line[len] = 0;
            const char *p = line;
            if (row == 1 && !strncmp(p, "\xef\xbb\xbf", 3)) p += 3;
            issue = parse(p, &m);
            if (issue || c == EOF) break;
            len = 0;
            ++row;
        } else if (len == MAX_LINE) {
            issue = "DBC line too long";
            break;
        } else line[len++] = (char)c;
    }
    if (ferror(fp)) issue = "DBC read error";
    fclose(fp);
    if (issue) snprintf(error, sizeof error, "L%d: %s", row, issue);
    else if (!count) strcpy(error, "No DBC signals");
    if (*error) { count = 0; return -1; }
    return count;
}

bool dbc_decode(const struct dbc_signal *s, const struct wb_can_frame *f, double *value)
{
    if (!s || !f || !value || f->rtr || f->id != s->id || f->extended != s->extended ||
        f->len > 8 || f->len < s->dlc || !s->bits || s->bits > 64) return false;
    unsigned bit = s->start;
    uint64_t raw = 0;
    for (unsigned i = 0; i < s->bits; ++i) {
        if (bit >= 8 * f->len) return false;
        uint64_t b = (f->data[bit/8] >> (bit%8)) & 1u;
        if (s->little) raw |= b << i;
        else raw = (raw << 1) | b;
        bit = next_bit(bit, s->little);
    }
    double number = (double)raw;
    if (s->is_signed && (raw & (UINT64_C(1) << (s->bits - 1)))) {
        uint64_t mask = UINT64_MAX >> (64 - s->bits);
        number = -(double)((~raw + 1) & mask);
    }
    double result = number * s->factor + s->offset;
    if (!isfinite(result)) return false;
    *value = result;
    return true;
}
