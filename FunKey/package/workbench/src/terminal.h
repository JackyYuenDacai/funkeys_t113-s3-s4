#ifndef WB_TERMINAL_H
#define WB_TERMINAL_H
#include "wb.h"

#define TERMINAL_EXPORT_CAP 32768
enum terminal_page { TERMINAL_PRESETS, TERMINAL_DECODE, TERMINAL_LOG };

/* Reset on successful port open. Timestamps are elapsed milliseconds since open. */
void terminal_reset(void);
void terminal_log(bool tx, const void *bytes, size_t len, uint32_t now_ms);
void terminal_open(enum terminal_page page);
void terminal_view(struct view *v);

/* -1 returns to monitor, 0 stays here. A positive result is a byte count
 * to review in the existing, separate confirmation dialog. Never transmits. */
int terminal_key(enum key key, unsigned char tx[8]);
int terminal_tap(int row, unsigned char tx[8]);

/* CSV in chronological order. Returns 0 if empty or capacity is insufficient. */
size_t terminal_export(char *dst, size_t cap);
#endif
