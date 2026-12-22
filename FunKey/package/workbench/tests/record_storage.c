/* Exercise the real CSV writer on a disposable mock card. */
#define _POSIX_C_SOURCE 200809L
#undef NDEBUG
#include "record_storage.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define make_dir(path) _mkdir(path)
#define pid() _getpid()
#else
#define make_dir(path) mkdir(path, 0700)
#define pid() getpid()
#endif

static const char header[] = "ms,type\n";
static const char sample[] = "12,CAN\n";

static void current(char *path, size_t cap)
{
    const char *name = record_storage_name();
    assert(record_storage_valid_name(name));
    int n = snprintf(path, cap, "%s/%s", RECORD_LOGS, name);
    assert(n > 0 && (size_t)n < cap);
}

static void verify(const char *path, const char *row, int rows)
{
    FILE *f = fopen(path, "rb");
    assert(f);
    char line[512];
    assert(fgets(line, sizeof(line), f) && !strcmp(line, header));
    for (int i = 0; i < rows; ++i)
        assert(fgets(line, sizeof(line), f) && !strcmp(line, row));
    assert(fgetc(f) == EOF && !ferror(f));
    assert(!fclose(f));
}

int main(void)
{
    char tmp[64], first[128], second[128], third[128];
    snprintf(tmp, sizeof(tmp), "wb-record-%ld", (long)pid());
    assert(!make_dir(tmp) && !chdir(tmp));
    assert(!record_storage_valid_name(NULL));
    assert(!record_storage_valid_name("../20261216-123456-000-rec-000001.csv"));
    assert(!record_storage_valid_name("20261216-123456-000-rec-0000/1.csv"));
    assert(!record_storage_valid_name("20261216-123456-000-rec-000001.csv.tmp"));
    assert(record_storage_flush() == -EBADF);
    assert(record_storage_open(NULL, 0) == -EINVAL);
    assert(record_storage_open("fields", 0) == -EINVAL);
    assert(record_storage_open(header, strlen(header)) == -EINVAL);

    size_t limit = strlen(header) + 2 * strlen(sample);
    assert(!record_storage_open(header, limit));
    assert(record_storage_open(header, limit) == -EBUSY);
    assert(record_storage_write("", 0) == -EINVAL);
    assert(record_storage_write("bad", 3) == -EINVAL);
    assert(record_storage_write("too long to fit in one part\n", 28) == -EFBIG);
    current(first, sizeof(first));
    assert(strstr(first, "-rec-000001.csv"));
    assert(!record_storage_write(sample, strlen(sample)));
    assert(!record_storage_flush());
    verify(first, sample, 1);
    assert(!record_storage_write(sample, strlen(sample)));
    assert(record_storage_parts() == 1); /* Exact fit */
    assert(!record_storage_write("13,MARK\n", 8));
    current(second, sizeof(second));
    assert(record_storage_parts() == 2 && strstr(second, "-rec-000002.csv"));
    assert(!record_storage_close() && !record_storage_close());
    verify(first, sample, 2);
    verify(second, "13,MARK\n", 1);

    /* Repeated session timestamps must not overwrite old files. Force a
     * collision during rotation and check the first file is still readable. */
    assert(!record_storage_open(header, limit));
    current(third, sizeof(third));
    assert(strcmp(third, first));
    char occupied[128];
    strcpy(occupied, third);
    strcpy(strstr(occupied, "000001.csv"), "000002.csv");
    FILE *f = fopen(occupied, "wb");
    assert(f && fputs(header, f) >= 0 && !fclose(f));
    for (int i = 0; i < 2; ++i) assert(!record_storage_write(sample, strlen(sample)));
    assert(record_storage_write(sample, strlen(sample)) == -EEXIST);
    assert(record_storage_flush() == -EEXIST);
    assert(record_storage_close() == -EEXIST);
    verify(occupied, NULL, 0);
    verify(third, sample, 2);
    verify(first, sample, 2);
    assert(!unlink(first) && !unlink(second) && !unlink(third) && !unlink(occupied));

    /* Real buffer drains and default 2 MiB rotation, including the header. */
    char big[257];
    memset(big, 'X', sizeof(big));
    big[255] = '\n';
    big[256] = 0;
    assert(!record_storage_open(header, 0));
    current(first, sizeof(first));
    for (int i = 0; i < 8193; ++i) assert(!record_storage_write(big, 256));
    current(second, sizeof(second));
    assert(!record_storage_close());
    verify(first, big, 8191);
    verify(second, big, 2);
    assert(!unlink(first) && !unlink(second));
    assert(!rmdir(RECORD_LOGS));

    /* A stale file or symlink in the directory chain must block recording. */
    f = fopen(RECORD_LOGS, "wb");
    assert(f && !fclose(f));
    assert(record_storage_open(header, 0) < 0);
    assert(!unlink(RECORD_LOGS));
#ifndef _WIN32
    assert(!symlink(".", RECORD_LOGS));
    assert(record_storage_open(header, 0) < 0);
    assert(!unlink(RECORD_LOGS));
#endif
    assert(!rmdir("mock-sd/mnt/FunKey/workbench"));
    assert(!rmdir("mock-sd/mnt/FunKey"));
    assert(!rmdir("mock-sd/mnt") && !rmdir("mock-sd"));
    assert(!chdir("..") && !rmdir(tmp));
    puts("Recording storage tests passed");
    return 0;
}
