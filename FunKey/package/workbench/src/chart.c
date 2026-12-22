#include "chart.h"
#include "theme.h"
#include "lvgl.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

/* Rows 0..7 form one panel. Leave 8 and 9 for normal selectable actions. */
enum { TOP = 264, BOTTOM = 943, RIGHT = 1003, STEP = 6,
       LEFT = RIGHT - (CHART_SAMPLES - 1) * STEP, BASE = 852 };

static bool intersects(lv_draw_ctx_t *ctx, int top, int bottom)
{
    return top <= ctx->clip_area->y2 && bottom >= ctx->clip_area->y1;
}

static void box(lv_draw_ctx_t *ctx, int x, int y, int w, int h, int r, unsigned color)
{
    if (w <= 0 || !intersects(ctx, y, y + h - 1)) return;
    lv_area_t area = {x, y, x+w-1, y+h-1};
    lv_draw_rect_dsc_t d;
    lv_draw_rect_dsc_init(&d);
    d.bg_color = lv_color_hex(color);
    d.bg_opa = LV_OPA_COVER;
    d.radius = r;
    lv_draw_rect(ctx, &d, &area);
}

static void label(lv_draw_ctx_t *ctx, int x, int cy, int w, const char *s,
                  const lv_font_t *font, unsigned color, lv_text_align_t align)
{
    if (!*s || !intersects(ctx, cy-32, cy+32)) return;
    /* A DBC may supply a long name or unit. Keep it inside its own cell. */
    char short_text[80];
    size_t n = strlen(s);
    if (lv_txt_get_width(s, n, font, 0, LV_TEXT_FLAG_NONE) > w) {
        font = &lv_font_montserrat_24;
        if (lv_txt_get_width(s, n, font, 0, LV_TEXT_FLAG_NONE) > w) {
            n = LV_MIN(n, sizeof(short_text)-4);
            memcpy(short_text, s, n);
            do {
                --n;
                while (n && ((unsigned char)s[n] & 0xc0) == 0x80) --n;
                strcpy(short_text+n, "...");
            } while (n && lv_txt_get_width(short_text, n+3, font, 0, LV_TEXT_FLAG_NONE) > w);
            s = short_text;
        }
    }
    int y = cy - font->line_height/2;
    lv_area_t area = {x, y, x+w-1, y+font->line_height-1};
    lv_draw_label_dsc_t d;
    lv_draw_label_dsc_init(&d);
    d.color = lv_color_hex(color);
    d.font = font;
    d.align = align;
    lv_draw_label(ctx, &d, &area, s, NULL);
}

/* Use double for scaling so opposite ends of the float range cannot
 * overflow when subtracted. Constant signals sit on the middle gridline. */
static int scale(double value, double lo, double hi, int pixels)
{
    if (!(lo < hi)) return pixels/2;
    if (value <= lo) return 0;
    if (value >= hi) return pixels;
    return (int)(((value-lo)/(hi-lo)) * pixels + 0.5);
}

static void gauge(lv_draw_ctx_t *ctx, const struct palette *c,
                  const struct chart_data *d, double lo, double hi, unsigned ink)
{
    if (!intersects(ctx, 446, 525)) return;
    bool fixed = isfinite(d->gauge_min) && isfinite(d->gauge_max) && d->gauge_min < d->gauge_max;
    if (fixed) {
        lo = d->gauge_min;
        hi = d->gauge_max;
    }
    double value = d->samples[d->count-1];
    bool outside = value < lo || value > hi;
    if (outside) ink = c->orange;
    int level = scale(value, lo, hi, 936);
    box(ctx, 72, 454, 936, 20, 10, c->bg);
    box(ctx, 72, 454, level, 20, 10, ink);
    for (int i = 1; i < 10; ++i)
        box(ctx, 71 + 936*i/10, 454, 3, 20, 0, c->tile);
    box(ctx, 67 + level, 446, 10, 36, 5, c->fg);
    char text[24];
    snprintf(text, sizeof(text), "%.6g", lo);
    label(ctx, 64, 503, 300, text, &lv_font_montserrat_24, c->dim, LV_TEXT_ALIGN_LEFT);
    snprintf(text, sizeof(text), "%.6g", hi);
    label(ctx, 716, 503, 300, text, &lv_font_montserrat_24, c->dim, LV_TEXT_ALIGN_RIGHT);
    label(ctx, 370, 503, 340, outside ? "Outside range" : fixed ? "DBC range" : "Auto range",
          &lv_font_montserrat_24, outside ? ink : c->dim, LV_TEXT_ALIGN_CENTER);
}

static void history(lv_draw_ctx_t *ctx, const struct palette *c,
                    const struct chart_data *d, double lo, double hi, unsigned ink)
{
    int top = d->is_gauge ? 554 : 472;
    if (!intersects(ctx, top-20, BOTTOM)) return;
    box(ctx, LEFT-16, top-16, RIGHT-LEFT+32, BASE-top+32, 16, c->bg);
    char text[24];
    for (int i = 0; i <= 4; ++i) {
        int y = top + (BASE-top)*i/4;
        box(ctx, LEFT, y, RIGHT-LEFT+1, 2, 0, c->edge);
        int x = LEFT + (RIGHT-LEFT)*i/4;
        box(ctx, x, top, 2, BASE-top+1, 0, c->edge);
        if (i % 2 || !intersects(ctx, y-16, y+16) || (lo == hi && i != 2)) continue;
        snprintf(text, sizeof(text), "%.5g", hi - (hi-lo)*i/4);
        label(ctx, 48, y, 160, text, &lv_font_montserrat_24, c->dim, LV_TEXT_ALIGN_RIGHT);
    }
    if (intersects(ctx, top-12, BASE+12)) {
        lv_draw_line_dsc_t line;
        lv_draw_line_dsc_init(&line);
        line.color = lv_color_hex(ink);
        line.width = 5;
        line.round_start = line.round_end = 1;
        lv_point_t prev = {0};
        for (unsigned i = 0; i < d->count; ++i) {
            lv_point_t point = {RIGHT - (int)(d->count-1-i)*STEP,
                                BASE - scale(d->samples[i], lo, hi, BASE-top)};
            if (i && intersects(ctx, LV_MIN(prev.y, point.y)-4, LV_MAX(prev.y, point.y)+4))
                lv_draw_line(ctx, &line, &prev, &point);
            prev = point;
        }
        box(ctx, RIGHT-10, prev.y-10, 21, 21, 11, ink);
        box(ctx, RIGHT-4, prev.y-4, 9, 9, 5, c->bg);
    }
    if (intersects(ctx, 880, 930)) {
        snprintf(text, sizeof(text), "%u sample%s", d->count, d->count==1 ? "" : "s");
        label(ctx, 48, 904, 160, text, &lv_font_montserrat_24, c->dim, LV_TEXT_ALIGN_RIGHT);
        label(ctx, LEFT-8, 904, 190, "-127", &lv_font_montserrat_24, c->dim, LV_TEXT_ALIGN_LEFT);
        label(ctx, 870, 904, 144, "Latest", &lv_font_montserrat_24, ink, LV_TEXT_ALIGN_RIGHT);
    }
}

void chart_draw(lv_draw_ctx_t *ctx, const struct chart_data *d, const struct palette *c)
{
    if (!d->visible || !intersects(ctx, TOP, BOTTOM)) return;
    box(ctx, 28, TOP, 1024, 680, 28, c->edge);
    box(ctx, 30, TOP+2, 1020, 676, 26, c->tile);
    unsigned ink = d->paused ? c->gold : c->focus;
    label(ctx, 64, 309, 740, d->name, &lv_font_montserrat_40, c->fg, LV_TEXT_ALIGN_LEFT);
    box(ctx, 825, 285, 190, 48, 24, c->bg);
    box(ctx, 847, 302, 14, 14, 7, ink);
    label(ctx, 865, 309, 139, d->paused ? "PAUSED" : "LIVE",
          &lv_font_montserrat_24, ink, LV_TEXT_ALIGN_CENTER);
    box(ctx, 64, 349, 952, 2, 0, c->edge);
    if (!d->count || d->count > CHART_SAMPLES) {
        label(ctx, 64, 633, 952, "Waiting for samples", &lv_font_montserrat_32, c->dim,
              LV_TEXT_ALIGN_CENTER);
        return;
    }
    double lo = d->samples[0], hi = lo;
    for (unsigned i = 0; i < d->count; ++i) {
        double value = d->samples[i];
        if (!isfinite(value)) return;
        if (value < lo) lo = value;
        if (value > hi) hi = value;
    }
    if (intersects(ctx, 358, 443)) {
        char text[64];
        snprintf(text, sizeof(text), "%.7g %s", d->samples[d->count-1], d->unit);
        label(ctx, 64, 400, 446, text, &lv_font_montserrat_48, ink, LV_TEXT_ALIGN_LEFT);
        for (int i = 0; i < 2; ++i) {
            int x = 546 + 244*i;
            box(ctx, x-21, 370, 2, 61, 0, c->edge);
            label(ctx, x, 380, 226, i ? "MAX" : "MIN",
                  &lv_font_montserrat_24, c->dim, LV_TEXT_ALIGN_LEFT);
            snprintf(text, sizeof(text), "%.6g", i ? hi : lo);
            label(ctx, x, 416, 226, text, &lv_font_montserrat_32, c->fg, LV_TEXT_ALIGN_LEFT);
        }
    }
    if (d->is_gauge) gauge(ctx, c, d, lo, hi, ink);
    history(ctx, c, d, lo, hi, ink);
}

void chart_invalidate(lv_obj_t *screen, const struct chart_data *old, const struct chart_data *next)
{
    if (!memcmp(old, next, sizeof(*next))) return;
    /* Keep the title, buttons and frame intact on normal streaming updates. */
    bool header = old->paused != next->paused || strcmp(old->name, next->name);
    /* The bottom Latest label follows the paused/live accent too. */
    bool footer = old->count != next->count || old->paused != next->paused;
    lv_area_t area = {44, header ? TOP+4 : 354, 1035, footer ? 932 : 870};
    lv_obj_invalidate_area(screen, &area);
}
