#ifndef WB_ANALYZER_H
#define WB_ANALYZER_H

#include "wb.h"
#include "wb_can.h"

/* Single UI thread. Use one monotonic millisecond clock for push and view. */
void analyzer_reset(void);
bool analyzer_push(const struct wb_can_frame *frame, uint32_t now_ms); /* freeze after this frame */
bool analyzer_armed(void);

void analyzer_open(bool trigger);
void analyzer_view(struct view *v, uint32_t now_ms);
bool analyzer_key(enum key k); /* true returns to the live monitor */
bool analyzer_tap(int row);

/* NULL frame writes the header. Result includes newline, excludes the
 * terminating NUL, or is a negative errno. A 96-byte buffer always fits. */
int analyzer_csv(const struct wb_can_frame *frame, char *dst, size_t cap);

#endif
