#ifndef WB_RECORD_STORAGE_H
#define WB_RECORD_STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

/* One session at a time. Supply complete CSV records, including the newline.
 * The size limit applies to each file including its header. Zero selects
 * 2 MiB. Call flush periodically, and close even after an I/O error.
 * Integer operations return 0 or negative errno. */
int record_storage_open(const char *csv_header, size_t rotate_bytes);
int record_storage_write(const char *row, size_t len);
int record_storage_flush(void);
int record_storage_close(void);
const char *record_storage_name(void);
unsigned record_storage_parts(void);

/* YYYYMMDD-HHMMSS-NNN-rec-000001.csv */
static inline bool record_storage_valid_name(const char *name)
{
    if (!name || strlen(name) != 34 || name[8] != '-' || name[15] != '-' ||
        strncmp(name + 19, "-rec-", 5) || strcmp(name + 30, ".csv")) return false;
    for (int i = 0; i < 30; ++i) {
        if (i == 8 || i == 15 || (i >= 19 && i < 24)) continue;
        if (name[i] < '0' || name[i] > '9') return false;
    }
    return true;
}

#if defined(WB_PC) || defined(_WIN32)
#define RECORD_LOGS "mock-sd/mnt/FunKey/workbench/logs"
#else
/* storage.c returns a pinned directory descriptor on the mounted SD card. */
int wb_open_log_directory(void);
#endif

#ifdef _WIN32
/* Validate each mock SD folder before enumerating or previewing captures. */
int record_storage_check_dir(void);
#endif
#endif
