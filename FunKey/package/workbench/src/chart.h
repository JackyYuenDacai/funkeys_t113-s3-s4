#ifndef WB_CHART_H
#define WB_CHART_H

#include <stdbool.h>

/* An owned snapshot keeps strip renders consistent while the port streams. */
enum { CHART_SAMPLES = 128 };
struct chart_data {
    bool visible, paused, is_gauge;
    unsigned count;
    float samples[CHART_SAMPLES]; /* oldest to newest */
    float gauge_min, gauge_max;   /* use visible range if min >= max */
    char name[48], unit[24];
};

struct _lv_draw_ctx_t;
struct _lv_obj_t;
struct palette;

void chart_draw(struct _lv_draw_ctx_t *ctx, const struct chart_data *data,
                const struct palette *colors);
void chart_invalidate(struct _lv_obj_t *screen, const struct chart_data *old,
                      const struct chart_data *next);

#endif
