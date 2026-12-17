#include "render.h"
#include "lvgl.h"

#include <stdio.h>
#include <string.h>

/* LVGL clips this draw callback to the dirty rectangles in the current strip.
 * No textures, animation timers, offscreen canvas or second framebuffer. */
enum {
    NAVY = 0x080f2b, TILE = 0x1b2b50, WHITE = 0xf6f8ff, FAINT = 0xadbfdf,
    MINT = 0x60f4c2, SKY = 0x6ec9ff, PEACH = 0xffae83, LILAC = 0xc39aff,
    GOLD = 0xffd764, ROW_Y = 230, ROW_H = 86
};
static enum page current;
static struct view model;
static int charge;
static bool has_touch;
static lv_font_t mono;
static lv_draw_ctx_t *ctx;

/* Give the regular digits and printable ASCII a common advance so byte
 * columns and the hex editor caret line up without another font asset. */
static bool fixed_glyph(const lv_font_t *font, lv_font_glyph_dsc_t *d,
                        uint32_t c, uint32_t next)
{
    (void)font;
    (void)next;
    const lv_font_t *base = &lv_font_montserrat_28;
    if (!base->get_glyph_dsc(base, d, c, 0)) return false;
    d->ofs_x = (22 - (int)d->box_w) / 2;
    d->adv_w = 22;
    return true;
}

static bool visible(int y, int h)
{
    return y <= ctx->clip_area->y2 && y + h > ctx->clip_area->y1;
}

static void box(int x, int y, int w, int h, int radius, unsigned rgb)
{
    if (w <= 0 || h <= 0 || !visible(y, h)) return;
    lv_area_t a = {x, y, x + w - 1, y + h - 1};
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    rect.bg_color = lv_color_hex(rgb);
    rect.bg_opa = LV_OPA_COVER;
    rect.radius = radius;
    lv_draw_rect(ctx, &rect, &a);
}

static void stroke(int x, int y, int end_x, int end_y, int width, unsigned rgb)
{
    lv_point_t a = {x, y}, b = {end_x, end_y};
    lv_draw_line_dsc_t line;
    lv_draw_line_dsc_init(&line);
    line.color = lv_color_hex(rgb);
    line.width = width;
    line.round_start = line.round_end = 1;
    lv_draw_line(ctx, &line, &a, &b);
}

static void text(int x, int center, int w, const char *s, const lv_font_t *font,
                 unsigned rgb, lv_text_align_t align)
{
    if (!s[0] || !visible(center - 35, 70)) return;
    const lv_font_t *sizes[] = {&lv_font_montserrat_40, &lv_font_montserrat_32,
                                &lv_font_montserrat_28, &lv_font_montserrat_24};
    for (unsigned i = 0; font != &mono && i < 4; i++) {
        if (font->line_height <= sizes[i]->line_height) continue;
        if (lv_txt_get_width(s, strlen(s), font, 0, LV_TEXT_FLAG_NONE) <= w) break;
        font = sizes[i];
    }
    int y = center - font->line_height / 2;
    lv_area_t area = {x, y, x + w - 1, y + font->line_height - 1};
    lv_draw_label_dsc_t label;
    lv_draw_label_dsc_init(&label);
    label.color = lv_color_hex(rgb);
    label.font = font;
    label.align = align;
    label.flag = LV_TEXT_FLAG_EXPAND;
    lv_draw_label(ctx, &label, &area, s, NULL);
}

static void cross(int x, int y, int size, unsigned rgb)
{
    int arm = size / 3;
    box(x, y + arm, size, arm, 5, rgb);
    box(x + arm, y, arm, size, 5, rgb);
}

static void status(void)
{
    cross(42, 35, 60, MINT);
    text(122, 65, 380, "FunKey", &lv_font_montserrat_48, WHITE, LV_TEXT_ALIGN_LEFT);
    if (charge < 0) {
        text(700, 65, 334, "T113", &lv_font_montserrat_32, FAINT, LV_TEXT_ALIGN_RIGHT);
        return;
    }
    char percent[12];
    snprintf(percent, sizeof(percent), "%d%%", charge);
    text(744, 65, 174, percent, &lv_font_montserrat_32, WHITE, LV_TEXT_ALIGN_RIGHT);
    box(940, 43, 88, 44, 9, WHITE);
    box(1029, 56, 8, 18, 2, WHITE);
    box(944, 47, 80, 36, 6, NAVY);
    box(949, 52, charge * 70 / 100, 26, 3, charge < 15 ? PEACH : MINT);
}

/* Pixel art for the Workbench header, drawn from a handful of primitives. */
static void board(void)
{
    if (!visible(109, 162)) return;
    const int ridge[] = {2,3,4,6,5,7,9,11,8,7,6,7,8,6,4,3,5,7,6,5,3,4,2};
    for (int i = 0; i < 23; i++) {
        int x = 424 + 16 * i, y = 250 - ridge[i] * 10;
        box(x, y, 16, 250 - y, 0, 0x20376a);
        if (ridge[i] >= 7) box(x, y, 16, 9, 0, 0x5578c5);
        box(x, y + 22, 16, 228 - y, 0, 0x152345);
    }
    box(797, 157, 211, 105, 12, 0x137076);
    box(797, 148, 211, 103, 12, 0x20b09e);
    for (int i = 0; i < 6; i++) {
        box(820 + i * 27, 150, 12, 11, 0, GOLD);
        box(820 + i * 27, 238, 12, 11, 0, GOLD);
    }
    box(860, 174, 75, 54, 5, NAVY);
    for (int i = 0; i < 4; i++) {
        box(846, 179 + i * 13, 14, 5, 0, WHITE);
        box(935, 179 + i * 13, 14, 5, 0, WHITE);
    }
    box(869, 182, 9, 9, 2, FAINT);
    box(973, 211, 16, 16, 3, MINT);
    for (int i = 0; i < 2; i++) {
        int x = 932 + i * 37, color = i ? SKY : PEACH;
        stroke(x, 155, x, 127, 8, color);
        stroke(x, 127, x + 19, 114, 8, color);
        stroke(x + 19, 114, x + 46, 132, 8, color);
        stroke(x + 46, 132, x + 46, 173, 8, color);
    }
    cross(749, 131, 18, MINT);
}

static lv_area_t tile_area(int i)
{
    int x = (i & 1) ? 550 : 28;
    int y = i < 2 ? 292 : 640 + (i / 2 - 1) * 163;
    return (lv_area_t){x, y, x + 501, y + (i < 2 ? 326 : 142)};
}

int render_tile_at(int x, int y)
{
    for (int i = 0; i < 8; i++) {
        lv_area_t a = tile_area(i);
        if (x >= a.x1 && x <= a.x2 && y >= a.y1 && y <= a.y2) return i;
    }
    return -1;
}

int render_row_at(int x, int y)
{
    int dy = y - ROW_Y - 34;
    if (dy < 0 || dy >= ROW_H * WB_ROWS || dy % ROW_H >= 78 || x < 28 || x > 1051)
        return -1;
    return dy / ROW_H;
}

enum { KEY_X0 = 24, KEY_Y0 = 1154, KEY_STEP = 174, KEY_W = 162, KEY_H = 80 };
static const enum key touch_keys[] = {WB_LEFT, WB_UP, WB_DOWN, WB_RIGHT, WB_A, WB_B};

int render_key_at(int x, int y)
{
    if (x < KEY_X0 || y < KEY_Y0 || y >= KEY_Y0 + KEY_H) return -1;
    int i = (x - KEY_X0) / KEY_STEP;
    if (i >= 6 || (x - KEY_X0) % KEY_STEP >= KEY_W) return -1;
    return touch_keys[i];
}

static void touch_footer(void)
{
    static const char *const labels[] = {
        LV_SYMBOL_LEFT, LV_SYMBOL_UP, LV_SYMBOL_DOWN, LV_SYMBOL_RIGHT, "A", "B"
    };
    text(32, 1131, 1016, model.hint, &lv_font_montserrat_24, FAINT, LV_TEXT_ALIGN_CENTER);
    for (int i = 0; i < 6; i++) {
        int x = KEY_X0 + i * KEY_STEP;
        box(x, KEY_Y0, KEY_W, KEY_H, 20, i == 4 ? MINT : TILE);
        text(x, KEY_Y0 + KEY_H / 2, KEY_W, labels[i], &lv_font_montserrat_32,
             i == 4 ? NAVY : WHITE, LV_TEXT_ALIGN_CENTER);
    }
}

static void feature(int x, int y, int i, unsigned bg)
{
    if (!visible(y, 327)) return;
    for (int k = 0; k < 9; k++)
        box(x + 51 + 50 * k, y + 38, 2, 164, 0, i ? 0x273760 : 0x14505b);
    for (int k = 0; k < 4; k++)
        box(x + 35, y + 52 + k * 45, 432, 2, 0, i ? 0x273760 : 0x14505b);
    if (i == 0) {
        for (int j = 0; j < 3; j++) {
            int u = x + 49 + j * 134;
            stroke(u, y + 171, u + 34, y + 171, 10, MINT);
            stroke(u + 34, y + 171, u + 34, y + 74, 10, MINT);
            stroke(u + 34, y + 74, u + 101, y + 74, 10, MINT);
            stroke(u + 101, y + 74, u + 101, y + 171, 10, MINT);
            stroke(u + 101, y + 171, u + 134, y + 171, 10, MINT);
            box(u + 25, y + 65, 18, 18, 9, MINT);
            box(u + 92, y + 162, 18, 18, 9, MINT);
        }
    } else {
        box(x + 114, y + 41, 274, 159, 20, SKY);
        box(x + 122, y + 49, 258, 143, 13, bg);
        stroke(x + 151, y + 78, x + 179, y + 99, 10, SKY);
        stroke(x + 179, y + 99, x + 151, y + 120, 10, SKY);
        box(x + 197, y + 115, 63, 10, 5, SKY);
        box(x + 146, y + 145, 192, 8, 4, SKY);
        box(x + 146, y + 166, 132, 8, 4, SKY);
    }
    text(x + 20, y + 259, 462, model.lines[i], &lv_font_montserrat_48, WHITE, LV_TEXT_ALIGN_CENTER);
}

static void home_screen(void)
{
    board();
    for (int i = 0; i < 8; i++) {
        lv_area_t a = tile_area(i);
        int x = a.x1, y = a.y1, h = a.y2 - y + 1;
        if (!visible(y, h)) continue;
        unsigned bg = i == 0 ? 0x0b3344 : i == 1 ? 0x1b2350 : TILE;
        int b = model.selected == i ? 7 : 0;
        if (b) box(x, y, 502, h, 34, MINT);
        box(x + b, y + b, 502 - b * 2, h - b * 2, 34 - b, bg);
        if (i < 2) {
            feature(x, y, i, bg);
            continue;
        }
        if (i == 2) {
            box(x + 43, y + 46, 54, 52, 9, LILAC);
            box(x + 51, y + 54, 38, 36, 5, bg);
            for (int j = 0; j < 3; j++) {
                box(x + 50 + j * 16, y + 35, 7, 13, 2, LILAC);
                box(x + 50 + j * 16, y + 96, 7, 13, 2, LILAC);
            }
        } else if (i == 3) {
            box(x + 34, y + 68, 76, 22, 5, PEACH);
            for (int j = 0; j < 4; j++)
                box(x + 40 + j * 18, y + 44, 9, 61, 4, PEACH);
        } else if (i == 5) {
            for (int j = 0; j < 4; j++)
                box(x + 42 + (j % 2) * 33, y + 42 + (j / 2) * 33, 26, 26, 6, MINT);
        } else if (i == 6) {
            box(x + 29, y + 46, 86, 50, 22, LILAC);
            cross(x + 40, y + 58, 27, bg);
            box(x + 79, y + 70, 10, 10, 5, bg);
            box(x + 93, y + 59, 10, 10, 5, bg);
        } else {
            text(x + 28, y + 71, 88, i == 4 ? LV_SYMBOL_FILE : LV_SYMBOL_SETTINGS,
                 &lv_font_montserrat_48, i == 4 ? SKY : GOLD, LV_TEXT_ALIGN_CENTER);
        }
        text(x + 134, y + 71, 345, model.lines[i], &lv_font_montserrat_40, WHITE, LV_TEXT_ALIGN_LEFT);
    }
    cross(54, 1161, 42, FAINT);
    text(115, 1182, 220, "Move", &lv_font_montserrat_32, WHITE, LV_TEXT_ALIGN_LEFT);
    for (int i = 0; i < 2; i++) {
        int x = 560 + i * 264;
        box(x, 1156, 52, 52, 26, WHITE);
        text(x, 1182, 52, i ? "B" : "A", &lv_font_montserrat_32, NAVY, LV_TEXT_ALIGN_CENTER);
        text(x + 71, 1182, 185, i ? "Back" : "Select", &lv_font_montserrat_32, WHITE, LV_TEXT_ALIGN_LEFT);
    }
}

static void paint(lv_event_t *ev)
{
    ctx = lv_event_get_draw_ctx(ev);
    if (current == PAGE_COLORS) {
        static const unsigned bars[] = {0xffffff,0xffff00,0x00ffff,0x00ff00,0xff00ff,0xff0000,0x0000ff,0};
        for (int i = 0; i < 8; i++) box(i * 135, 0, 135, 1240, 0, bars[i]);
        return;
    }
    status();
    text(42, 168, 956, model.title, &lv_font_montserrat_48, WHITE, LV_TEXT_ALIGN_LEFT);
    if (current == PAGE_HOME) {
        home_screen();
        return;
    }
    text(44, 221, 994, model.subtitle, &lv_font_montserrat_28, SKY, LV_TEXT_ALIGN_LEFT);
    for (int i = 0; i < WB_ROWS; i++) {
        int y = ROW_Y + 34 + ROW_H * i;
        if (!visible(y, 80)) continue;
        bool active = i == model.selected;
        unsigned ink = active ? MINT : i == 9 && model.selected < 0 ? SKY : WHITE;
        if (active) box(28, y, 1024, 78, 19, MINT);
        if (model.lines[i][0] || active)
            box(32, y + 4, 1016, 70, 15, active ? 0x0b3344 : TILE);
        text(54, y + 39, 972, model.lines[i], &mono, ink, LV_TEXT_ALIGN_LEFT);
    }
    if (has_touch)
        touch_footer();
    else
        text(32, 1182, 1016, model.hint, &lv_font_montserrat_32, FAINT, LV_TEXT_ALIGN_CENTER);
}

void render_init(bool touch)
{
    has_touch = touch;
    mono = lv_font_montserrat_28;
    mono.get_glyph_dsc = fixed_glyph;
    lv_obj_t *screen = lv_scr_act();
    lv_obj_remove_style_all(screen);
    lv_obj_set_style_bg_color(screen, lv_color_hex(NAVY), 0);
    lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(screen, paint, LV_EVENT_DRAW_MAIN, NULL);
}

void render_view(enum page page, const struct view *v, int battery)
{
    lv_obj_t *screen = lv_scr_act();
    if (page != current || charge != battery || strcmp(model.title, v->title) ||
        strcmp(model.subtitle, v->subtitle) || strcmp(model.hint, v->hint)) {
        lv_obj_invalidate(screen);
    } else {
        for (int i = 0; i < (page == PAGE_HOME ? 8 : WB_ROWS); i++) {
            if ((model.selected == i) == (v->selected == i) && !strcmp(model.lines[i], v->lines[i]))
                continue;
            int y = ROW_Y + 34 + i * ROW_H;
            lv_area_t area = page == PAGE_HOME ? tile_area(i) : (lv_area_t){28, y, 1051, y + 79};
            lv_obj_invalidate_area(screen, &area);
        }
    }
    current = page;
    charge = battery;
    model = *v;
}
