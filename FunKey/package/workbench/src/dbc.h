#ifndef WB_DBC_H
#define WB_DBC_H

#include "wb_can.h"

enum { DBC_FILES = 32, DBC_NAME = 96, DBC_SIGNALS = 256 };

struct dbc_signal {
    char name[64], unit[24];
    double min, max, factor, offset;
    unsigned id, dlc, start, bits;
    bool extended, little, is_signed;
};

/* SD-relative FunKey/workbench/dbc. Select only basenames from this folder.
 * List/load return counts or -1. The table belongs to the foreground tool
 * and is invalidated on every load, including a failed import. */
int dbc_list(char names[][DBC_NAME], int cap);
int dbc_load(const char *basename);
const char *dbc_error(void);
int dbc_count(void);
const struct dbc_signal *dbc_get(int index);
bool dbc_decode(const struct dbc_signal *s, const struct wb_can_frame *f, double *value);

#endif
