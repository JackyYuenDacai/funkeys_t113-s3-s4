#include "render.h"
#include "toolbox.h"
#include "brand.h"
#include "motion.h"
#include "damage.h"
#include "games.h"
#include "utilities.h"
#include "appearance.h"
#include "skins.h"
#include <stdlib.h>
#include "lvgl.h"

#include <stdio.h>
#include <string.h>

static enum skin skin;
static const struct palette *colors = &palettes[WAVE];
#define NAVY (colors->bg)
#define TILE (colors->tile)
#define WHITE (colors->fg)
#define FAINT (colors->dim)
#define MINT (colors->focus)
#define SKY (colors->blue)
#define PEACH (colors->orange)
#define LILAC (colors->violet)
#define GOLD (colors->gold)
enum { ROW_Y=230, ROW_H=86 };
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
    if(appearance_active()->atlas && font!=&mono &&
       atlas_label(ctx,x,center,w,s,rgb,align,font->line_height)) return;
    if(appearance_active()->pixel && font!=&mono && font->line_height>=lv_font_montserrat_32.line_height &&
       pixel_label(ctx,x,center,w,s,rgb,align,font==&lv_font_montserrat_48 ? 6 :
          font==&lv_font_montserrat_40 ? 5 : 4)) return;
    const lv_font_t *sizes[] = {&lv_font_montserrat_40, &lv_font_montserrat_32,
                                &lv_font_montserrat_28, &lv_font_montserrat_24};
    for (unsigned i = 0; font != &mono && i < 4; i++) {
        if (font->line_height <= sizes[i]->line_height) continue;
        if (lv_txt_get_width(s, strlen(s), font, 0, LV_TEXT_FLAG_NONE) <= w) break;
        font = sizes[i];
    }
    lv_font_t game_font;
    char shortened[100];
    if (current == PAGE_HOME || current == PAGE_GAMES || current == PAGE_CONNECTIONS || current == PAGE_UTILITY || current == PAGE_APPEARANCE) {
        game_font = *font;
        game_font.fallback = &lv_font_simsun_16_cjk;
        font = &game_font;
        if (lv_txt_get_width(s, strlen(s), font, 0, LV_TEXT_FLAG_NONE) > w) {
            size_t n = strlen(s);
            if (n > sizeof(shortened) - 4) n = sizeof(shortened) - 4;
            memcpy(shortened, s, n);
            do {
                if (n) n--;
                while (n && ((unsigned char)s[n] & 0xc0) == 0x80) n--;
                strcpy(shortened + n, "...");
            } while (n && lv_txt_get_width(shortened, n + 3, font, 0, LV_TEXT_FLAG_NONE) > w);
            s = shortened;
        }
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
    if (model.low_battery) {
        box(32, 29, 318, 72, 22, PEACH);
        text(32, 65, 318, "Save now", &lv_font_montserrat_40, NAVY, LV_TEXT_ALIGN_CENTER);
    } else {
        cross(42, 35, 60, MINT);
        text(122, 65, 380, "T113Boy", &lv_font_montserrat_48, WHITE, LV_TEXT_ALIGN_LEFT);
    }
#ifdef WB_PC
    if (model.controller_battery < 0) {
        box(370, 40, 174, 50, 22, TILE);
        text(370, 65, 174, "PC DEMO", &lv_font_montserrat_24, SKY, LV_TEXT_ALIGN_CENTER);
    }
#endif
    char percent[12];
    if (model.controller_battery >= 0) {
        /* The gamepad percentage belongs to the peripheral beside it. */
        unsigned ink = model.controller_battery < 15 ? PEACH : SKY;
        box(384, 45, 68, 35, 16, ink);
        stroke(396, 62, 389, 82, 15, ink);
        stroke(440, 62, 447, 82, 15, ink);
        cross(392, 53, 18, NAVY);
        box(426, 61, 8, 8, 4, NAVY);
        box(435, 53, 8, 8, 4, NAVY);
        snprintf(percent, sizeof(percent), "%d%%", model.controller_battery);
        text(465, 65, 107, percent, &lv_font_montserrat_32, ink, LV_TEXT_ALIGN_LEFT);
    }
    text(592,65,62,model.volume == 0 ? LV_SYMBOL_MUTE : LV_SYMBOL_VOLUME_MAX,
         &lv_font_montserrat_40, WHITE, LV_TEXT_ALIGN_CENTER);
    if (model.volume >= 0) snprintf(percent,sizeof(percent),"%d%%",model.volume);
    else strcpy(percent,"--");
    text(657,65,116,percent,&lv_font_montserrat_32,WHITE,LV_TEXT_ALIGN_LEFT);
    if (charge >= 0) snprintf(percent, sizeof(percent), "%d%%", charge);
    else strcpy(percent,"--");
    text(770, 65, 148, percent, &lv_font_montserrat_32, model.low_battery ? PEACH : WHITE, LV_TEXT_ALIGN_RIGHT);
    box(940, 43, 88, 44, 9, WHITE);
    box(1029, 56, 8, 18, 2, WHITE);
    box(944, 47, 80, 36, 6, NAVY);
    box(949, 52, charge * 70 / 100, 26, 3, model.low_battery ? PEACH : MINT);
}

/* Artwork uses a 100 unit square. Keep paths resolution-independent so a
 * single icon can serve a status badge, a tile and a confirmation screen. */


static void arc(int x, int y, int radius, int start, int end, int width, unsigned color)
{
    lv_point_t center = {x, y};
    lv_draw_arc_dsc_t dsc;
    lv_draw_arc_dsc_init(&dsc);
    dsc.width = width;
    dsc.rounded = 1;
    dsc.color = lv_color_hex(color);
    lv_draw_arc(ctx, &dsc, &center, radius, start, end);
}

static void icon(enum icon id, int x, int y, int size, unsigned ink, unsigned bg)
{
    if (!visible(y-size/2, size+1) || x+size/2 < ctx->clip_area->x1 ||
        x-size/2 > ctx->clip_area->x2) return;
    const struct icon_image *custom=appearance_icon(id);
    if(custom->rgba) {
        int left=x-size/2, top=y-size/2;
        int stride=lv_area_get_width(ctx->buf_area);
        for(int j=LV_MAX(top,ctx->clip_area->y1); j<=ctx->clip_area->y2 && j<top+size; j++) {
            int row=(j-top)*custom->size/size;
            lv_color_t *line=(lv_color_t *)ctx->buf+(j-ctx->buf_area->y1)*stride;
            for(int i=LV_MAX(left,ctx->clip_area->x1); i<=ctx->clip_area->x2 && i<left+size; i++) {
                const unsigned char *p=custom->rgba+4*(row*custom->size+(i-left)*custom->size/size);
                lv_color_t *pixel=line+i-ctx->buf_area->x1;
                *pixel=lv_color_mix(lv_color_make(p[0],p[1],p[2]),*pixel,p[3]);
            }
        }
        return;
    }
    x -= size/2;
    y -= size/2;
#define S(n) (((n)*size+50)/100)
#define LINE(a,b,c,d,w) stroke(x+S(a),y+S(b),x+S(c),y+S(d),S(w),ink)
#define RECT(a,b,c,d,r,k) box(x+S(a),y+S(b),S(c),S(d),S(r),k)
#define DISC(a,b,r,k) RECT((a)-(r),(b)-(r),2*(r),2*(r),r,k)
#define ARC(a,b,r,f,t,w) arc(x+S(a),y+S(b),S(r),f,t,S(w),ink)
    switch (id) {
    case FONT_SHEET: case PARTICLES: case ICON_COUNT: return;
    case MOON:
        DISC(46,54,40,ink); DISC(64,36,36,bg);
        LINE(67,10,67,35,6); LINE(55,22,79,22,6);
        LINE(86,41,86,53,5); LINE(80,47,92,47,5);
        break;
    case RELOAD:
        ARC(50,52,41,320,274,12);
        LINE(50,17,36,4,10); LINE(50,17,36,31,10);
        break;
    case SHUTDOWN:
        ARC(50,54,40,303,237,12); LINE(50,10,50,49,12); break;
    case SUN:
        DISC(50,50,23,ink);
        LINE(50,6,50,15,8); LINE(50,85,50,94,8);
        LINE(6,50,15,50,8); LINE(85,50,94,50,8);
        LINE(19,19,25,25,8); LINE(75,75,81,81,8);
        LINE(19,81,25,75,8); LINE(75,25,81,19,8); break;
    case TOOLBOX:
        RECT(31,10,38,24,7,ink); RECT(39,18,22,14,2,bg);
        RECT(6,28,88,60,10,ink); RECT(5,50,90,6,0,bg);
        RECT(39,43,22,23,4,bg); RECT(45,49,10,11,1,ink); break;
    case NOTE:
        LINE(34,20,34,76,10); LINE(82,10,82,65,10);
        LINE(34,20,82,10,10); LINE(34,30,82,20,10);
        DISC(24,76,15,ink); DISC(72,65,15,ink); break;
    case PAUSE:
        RECT(23,14,19,72,4,ink); RECT(58,14,19,72,4,ink); break;
    case PREVIOUS: case NEXT: {
        int d=id==NEXT ? 1 : -1;
        LINE(50+d*32,18,50+d*32,82,10);
        for (int i=0; i<13; i++) LINE(50+d*(i*4-32),19+i*5/2,50+d*(i*4-32),81-i*5/2,11);
        break;
    }
    case PLAY:
        for (int i=0; i<14; i++) LINE(27+i*4,16+i*5/2,27+i*4,84-i*5/2,13);
        break;
    case PLUS: case MINUS:
        LINE(18,50,82,50,12);
        if (id == PLUS) LINE(50,18,50,82,12);
        break;
    case HOME:
        LINE(9,46,50,12,10); LINE(50,12,91,46,10);
        RECT(18,41,64,49,7,ink); RECT(31,31,38,21,6,ink);
        RECT(42,60,16,31,4,bg); break;
    case SLIDERS:
        for (int i=0; i<3; i++) {
            int a = i==1 ? 66 : 34, b = 21+i*29;
            LINE(11,b,89,b,8); DISC(a,b,14,ink); DISC(a,b,6,bg);
        }
        break;
    case MENU: case DOCUMENT:
        if (id==DOCUMENT) {
            RECT(16,6,68,88,12,ink); RECT(24,14,52,72,6,bg);
            LINE(36,32,64,32,7); LINE(36,50,64,50,7); LINE(36,68,51,68,7);
        } else for (int i=0; i<3; i++) LINE(14,24+i*26,86,24+i*26,10);
        break;
    case CHIP:
        for (int i=26;i<=74;i+=24) {
            LINE(i,7,i,93,7); LINE(7,i,93,i,7);
        }
        RECT(14,14,72,72,12,ink); RECT(24,24,52,52,6,bg);
        RECT(34,34,32,32,5,ink); break;
    case PAD:
        LINE(26,39,17,72,25); LINE(74,39,83,72,25);
        RECT(10,20,80,47,21,ink);
        RECT(19,40,24,8,3,bg); RECT(27,32,8,24,3,bg);
        DISC(64,49,6,bg); DISC(76,37,6,bg); break;
    case GRID: case COLORS:
        for (int i=0;i<4;i++) {
            int a=10+44*(i%2), b=10+44*(i/2);
            RECT(a,b,35,35,id==COLORS ? 18 : 9,ink);
            if (i==3) RECT(a+8,b+8,19,19,4,bg);
        }
        break;
    case PINS:
        RECT(6,36,88,28,6,ink);
        for (int i=17;i<90;i+=22) {
            LINE(i,16,i,34,8); LINE(i,64,i,84,8); DISC(i,50,5,bg);
        }
        break;
    case SCOPE:
        LINE(6,72,26,72,9); LINE(26,72,26,28,9); LINE(26,28,69,28,9);
        LINE(69,28,69,72,9); LINE(69,72,94,72,9); break;
    case CONSOLE: case SCREEN: case PHOTO:
        RECT(5,15,90,66,12,ink); RECT(13,23,74,50,6,bg);
        if (id==CONSOLE) {
            LINE(29,35,42,48,7); LINE(42,48,29,61,7); LINE(53,61,70,61,7);
        } else if (id==SCREEN) LINE(33,91,67,91,7);
        else {
            DISC(31,39,7,ink); LINE(20,69,40,53,8);
            LINE(40,53,48,60,8); LINE(48,60,66,42,8); LINE(66,42,86,63,8);
        }
        break;
    case INFO: case ALERT: case TIME:
        DISC(50,50,42,ink); DISC(50,50,33,bg);
        if (id==TIME) { LINE(50,28,50,51,8); LINE(50,51,66,60,8); }
        else if (id==INFO) { DISC(50,32,6,ink); LINE(50,49,50,70,10); }
        else { LINE(50,30,50,52,10); DISC(50,68,6,ink); }
        break;
    case FOLDER:
        RECT(5,18,41,38,9,ink); RECT(5,29,90,55,10,ink);
        RECT(5,39,90,6,1,bg); break;
    case SAVE:
        RECT(10,10,80,80,10,ink); RECT(30,10,39,28,4,bg);
        RECT(25,49,50,34,6,bg); LINE(36,61,64,61,5); LINE(36,72,64,72,5); break;
    case FIND:
        DISC(42,42,34,ink); DISC(42,42,24,bg); LINE(65,65,89,89,11); break;
    case CARD:
        RECT(17,7,66,86,9,ink); RECT(27,17,46,32,4,bg);
        for (int i=32;i<=68;i+=12) RECT(i-3,73,6,20,2,bg);
        break;
    case PULSE:
        LINE(5,54,27,54,8); LINE(27,54,39,17,8); LINE(39,17,54,84,8);
        LINE(54,84,69,38,8); LINE(69,38,77,54,8); LINE(77,54,95,54,8); break;
    case USB:
        LINE(50,15,50,83,8); LINE(38,23,50,9,7); LINE(50,9,62,23,7);
        LINE(50,69,24,50,7); LINE(24,50,24,39,7); DISC(24,36,9,ink);
        LINE(50,57,76,41,7); RECT(68,24,16,18,3,ink); DISC(50,83,10,ink); break;
    case RADIO:
        ARC(50,80,63,230,310,10); ARC(50,80,43,230,310,10);
        ARC(50,80,23,230,310,10); DISC(50,80,6,ink); break;
    case BT:
        LINE(44,8,44,92,8); LINE(44,8,73,31,8); LINE(73,31,20,70,8);
        LINE(44,92,73,69,8); LINE(73,69,20,30,8); break;
    case CELL:
        RECT(4,24,83,52,10,ink); RECT(12,32,67,36,4,bg);
        RECT(18,38,41,24,3,ink); RECT(91,40,6,20,3,ink); break;
    case SOUND:
        RECT(6,36,29,28,5,ink);
        for(int i=0;i<7;i++) LINE(24+i*4,38-i*3,24+i*4,62+i*3,9);
        ARC(48,50,28,317,43,8); ARC(48,50,46,317,43,8); break;
    case HAND:
        DISC(45,32,26,ink); DISC(45,32,18,bg);
        LINE(45,32,45,70,13); LINE(21,59,45,84,12);
        RECT(40,51,42,40,12,ink); LINE(56,49,74,55,12); break;
    case OK:
        LINE(14,51,39,75,11); LINE(39,75,86,25,11); break;
    case CROSS:
        LINE(21,21,79,79,11); LINE(21,79,79,21,11); break;
    case BACK:
        LINE(16,50,83,50,9); LINE(16,50,46,20,9); LINE(16,50,46,80,9); break;
    case STAR: {
        const int p[][2]={{50,7},{62,35},{93,38},{70,59},{77,90},{50,74},
                          {23,90},{30,59},{7,38},{38,35},{50,7}};
        for(int i=0;i<10;i++) LINE(p[i][0],p[i][1],p[i+1][0],p[i+1][1],7);
        break;
    }
    case LAYERS:
        LINE(10,32,50,12,8); LINE(50,12,90,32,8);
        for(int i=32;i<=68;i+=18) {
            LINE(10,i,50,i+20,8); LINE(50,i+20,90,i,8);
        }
        break;
    case UP: case DOWN: {
        int top=id==UP ? 15 : 85, end=id==UP ? 43 : 57;
        LINE(50,15,50,85,10); LINE(50,top,22,end,10); LINE(50,top,78,end,10);
        break;
    }
    case IN: case OUT: {
        int a=id==IN ? 41 : 13, b=54-a;
        LINE(13,13,41,41,8); LINE(59,59,87,87,8);
        LINE(a,a,a,b,8); LINE(a,a,b,a,8);
        LINE(100-a,100-a,100-a,100-b,8); LINE(100-a,100-a,100-b,100-a,8);
        break;
    }
    }
#undef S
#undef LINE
#undef RECT
#undef DISC
#undef ARC
}

static lv_area_t rect(int x,int y,int w,int h)
{
    return (lv_area_t){x,y,x+w-1,y+h-1};
}

/* Painting, touch targets and partial invalidation use identical bounds. */
static lv_area_t tile_area(int i)
{
    int x=28+i%2*522;
    if(current==PAGE_UTILITIES) {
        if(i==WEB_BROWSER) return rect(28,218,1024,208);
        if(i==MUSIC) return rect(28,958,1024,146);
        return rect(x,442+i/2*172,502,156);
    }
    if(i==HOME_RECENT) return rect(28,930,1024,174);
    return rect(x,292+i/2*319,502,299);
}

static int shortcuts(void)
{
    return model.lines[7][0] ? 3 : model.lines[6][0] ? 2 : model.lines[5][0] ? 1 : 0;
}

static lv_area_t action_area(int i)
{
    if(current==PAGE_GESTURES && i>=5) return rect(28+(i-5)*522,929,502,90);
    if(current==PAGE_GESTURES || current==PAGE_SOUNDS) return rect(28,262+i*132,1024,116);
    if (current==PAGE_TOOLS)
        return rect(28+i/TOOL_ROWS*348,262+i%TOOL_ROWS*170,328,154);
    if (current==PAGE_SETTINGS) {
        int h=170;
        return rect(28+i/5*522,262+i%5*h,502,h-16);
    }
    if (current==PAGE_APPEARANCE) {
        if(i<3) return rect(119+i*285,260,272,214);
        if(i==EXPORT_ROW || i==RELOAD_ROW || i==MOTION_ROW)
            return rect(i==EXPORT_ROW ? 28 : i==RELOAD_ROW ? 376 : 724,494,328,120);
        if(i==THEME_PREV || i==THEME_NEXT) return rect(i==THEME_PREV ? 28 : 979,260,74,214);
        if(i==WALLPAPER_ROW) return rect(219,888,642,182);
        return rect(i==WALL_PREV ? 28 : 879,888,173,182);
    }
    if (model.dialog) {
        int yes=current==PAGE_POWER ? CONFIRM_ROW : 1;
        if (model.selected>=0 && (i==0 || i==yes))
            return rect(i ? 550 : 28,current==PAGE_POWER ? 820 : 510,502,218);
    } else if(current==PAGE_POWER && i==AUTO_SLEEP) {
        return rect(28,948,1024,142);
    } else if(current==PAGE_POWER && i<3) {
        return rect(28+i*348,324,328,392);
    } else if(current==PAGE_QUICK) {
        if (model.in_game) {
            bool slots = model.game_mask >= 0;
            if (i == GAME_RESTART || i == GAME_EXIT) {
                if (!model.lines[i][0]) return rect(-2,-2,1,1);
                bool both = model.lines[GAME_RESTART][0] && model.lines[GAME_EXIT][0];
                return rect(both && i == GAME_EXIT ? 550 : 28, slots ? 951 : 792,
                            both ? 502 : 1024, slots ? 127 : 237);
            }
            if (slots) {
                if (!i) return rect(28,267,1024,114);
                if (i <= 4) return rect(i%2 ? 28 : 878,686+(i-1)/2*132,174,116);
                /* Keep both state buttons clear of the confirmation targets. */
                if (i == GAME_SAVE || i == GAME_LOAD) return rect(i == GAME_SAVE ? 28 : 550,396,502,104);
                if (i >= GAME_SLOT && i < GAME_SLOT + GAME_SLOTS)
                    return rect(29+(i-GAME_SLOT)*115,574,102,96);
            }
            if (i > 4) return rect(-2,-2,1,1);
        }
        if (!i) return rect(28,267,1024,154);
        if (i<=4) return rect(i%2 ? 28 : 878,446+(i-1)/2*173,174,149);
        int n=shortcuts();
        if (i<5+n) return rect(28+(i-5)*(1044/n),792,1044/n-20,237);
    }
    return rect(-2,-2,1,1);
}

static bool inside(lv_area_t a,int x,int y)
{
    return x>=a.x1 && x<=a.x2 && y>=a.y1 && y<=a.y2;
}

static int tile_count(enum page page)
{
    return page==PAGE_HOME ? HOME_COUNT : UTILITY_COUNT;
}

static lv_area_t transport(int i)
{
    return rect(28+i*348,357,328,143);
}

int render_tile_at(int x, int y)
{
    for(int i=0;i<tile_count(current);i++) if(inside(tile_area(i),x,y)) return i;
    return -1;
}

int render_row_at(int x,int y)
{
    if (current==PAGE_QUICK && model.in_game) {
        for (int i=0; i<GAME_SLOT + GAME_SLOTS; ++i) {
            if (i==GAME_LOAD && !(model.game_mask & (1 << model.game_slot))) continue;
            if (inside(action_area(i),x,y)) return i;
        }
        return -1;
    }
    int n=current==PAGE_POWER ? CONFIRM_ROW+1 : current==PAGE_QUICK ? 8 :
          current==PAGE_TOOLS ? TOOL_COUNT : current==PAGE_SETTINGS ? WB_ROWS : current==PAGE_APPEARANCE ? MOTION_ROW+1 :
          current==PAGE_GESTURES ? 7 : current==PAGE_SOUNDS ? 5 : 0;
    if(n) {
        for(int i=0;i<n;i++) if(inside(action_area(i),x,y)) return i;
        return -1;
    }
    if(model.music && y<ROW_Y+34+MUSIC_FIRST*ROW_H) {
        for(int i=0;i<MUSIC_FIRST;i++) if(inside(transport(i),x,y)) return i;
        return -1;
    }
    if (model.chart.visible && inside(rect(28,264,1024,680),x,y)) return 0;
    int dy=y-ROW_Y-34;
    if(dy<0 || dy>=ROW_H*WB_ROWS || dy%ROW_H>=78 || x<28 || x>1051) return -1;
    return dy/ROW_H;
}

/* The cached layer holds the stationary UI. Record the exposed wallpaper
 * and panel interiors as they are drawn. Later text and icons mask motion. */
static lv_color_t *scene;
static uint8_t *light;
static bool pending;
static void remember(lv_area_t area,int transmission)
{
    lv_area_t clip;
    if(!scene || !_lv_area_intersect(&clip,&area,ctx->clip_area)) return;
    int width=lv_area_get_width(&clip);
    for(int y=clip.y1;y<=clip.y2;y++) {
        int dest=y*WALL_W+clip.x1;
        int src=(y-ctx->buf_area->y1)*lv_area_get_width(ctx->buf_area)+clip.x1-ctx->buf_area->x1;
        memcpy(scene+dest,(lv_color_t *)ctx->buf+src,width*sizeof(*scene));
        memset(light+dest,transmission,width);
    }
}

static void panel(lv_area_t a,unsigned color,bool active)
{
    int x=a.x1,y=a.y1,w=lv_area_get_width(&a),h=lv_area_get_height(&a);
    if(!visible(y,h)) return;
    int line=active ? 6 : skin==WAVE ? 2 : 4;
    int r=skin==WAVE ? LV_MIN(36,h/3) : skin==ARCADE ? 4 : 14;
    int shadow=skin==WAVE ? 0 : 7;
    const struct animation *motion=&appearance_active()->animation;
    if(motion->count && motion->panel_opacity<100) {
        if(shadow) box(x,y+h-shadow,w,shadow,0,colors->shadow);
        lv_draw_rect_dsc_t tile;
        lv_draw_rect_dsc_init(&tile);
        tile.bg_color=lv_color_hex(active ? color : TILE);
        tile.bg_opa=active ? LV_OPA_80 : motion->panel_opacity*255/100;
        tile.border_color=lv_color_hex(active ? color : colors->edge);
        tile.border_width=line;
        tile.radius=r;
        a.y2-=shadow;
        lv_draw_rect(ctx,&tile,&a);
        remember(rect(x+line,y+line,w-2*line,h-shadow-2*line),
                 active ? 16 : 100-motion->panel_opacity);
    } else {
        if(shadow) box(x,y+shadow,w,h-shadow,r,colors->shadow);
        box(x,y,w,h-shadow,r,active ? color : colors->edge);
        box(x+line,y+line,w-2*line,h-shadow-2*line,LV_MAX(0,r-line),active ? color : TILE);
    }
    if(skin==ARCADE) {
        box(x+10,y+6,w-20,4,0,active ? WHITE : colors->edge);
        box(x+7,y+10,4,h-shadow-21,0,active ? WHITE : colors->edge);
    }
}

static unsigned tint(int i)
{
    const unsigned palette[]={MINT,SKY,LILAC,PEACH,SKY,MINT,LILAC,GOLD};
    return palette[i%8];
}

static void badge(enum icon id,int x,int y,int size,unsigned color,bool active)
{
    unsigned bg=active ? color : NAVY;
    if(!active) box(x-size/2,y-size/2,size,size,skin==ARCADE ? 4 : size/3,bg);
    icon(id,x,y,size*3/4,active ? NAVY : color,bg);
}

static void home_screen(void)
{
    static const enum icon home[HOME_COUNT]={PAD,GRID,TOOLBOX,SLIDERS,TIME};
    static const enum icon utilities[UTILITY_COUNT]={SAVE,FOLDER,FIND,CARD,PHOTO,TIME,NOTE,RADIO};
    for(int i=0;i<tile_count(current);i++) {
        lv_area_t a=tile_area(i);
        int x=a.x1,y=a.y1,h=lv_area_get_height(&a);
        if(!visible(y,h)) continue;
        bool active=model.selected==i;
        unsigned color=tint(i),fg=active ? NAVY : WHITE;
        panel(a,color,active);
        if(current==PAGE_HOME && i==HOME_RECENT) {
            badge(TIME,x+92,y+85,120,color,active);
            text(x+182,y+57,726,model.lines[i],&lv_font_montserrat_40,fg,LV_TEXT_ALIGN_LEFT);
            text(x+182,y+113,726,*model.subtitle ? model.subtitle : "No games played yet",
                 &lv_font_montserrat_32,active ? NAVY : FAINT,LV_TEXT_ALIGN_LEFT);
            text(x+904,y+84,84,LV_SYMBOL_RIGHT,&lv_font_montserrat_40,active ? NAVY : color,LV_TEXT_ALIGN_CENTER);
        } else if(current==PAGE_HOME) {
            int cx=x+251,cy=y+113;
            unsigned base=active ? color : TILE;
            for(int k=-4;k<=4;k++) for(int j=-2;j<=2;j++) {
                if(abs(k)<=2) continue;
                box(cx+k*46-3,cy+j*37-3,7,7,3,active ? NAVY : colors->edge);
            }
            icon(home[i],cx,cy,180,active ? NAVY : color,base);
            text(x+12,y+240,478,model.lines[i],&lv_font_montserrat_48,fg,LV_TEXT_ALIGN_CENTER);
        } else if(i==WEB_BROWSER || i==MUSIC) {
            bool web=i==WEB_BROWSER;
            if(web) {
                int cx=x+108,cy=y+h/2;
                unsigned c=active ? NAVY : color;
                arc(cx,cy,61,0,360,8,c);
                arc(cx-64,cy,89,322,38,7,c);
                arc(cx+64,cy,89,142,218,7,c);
                for(int k=-1;k<=1;k++) {
                    int half=k ? 48 : 54;
                    stroke(cx-half,cy+26*k,cx+half,cy+26*k,7,c);
                }
            } else badge(utilities[i],x+108,y+h/2,116,color,active);
            text(x+216,y+h/2-(web ? 23 : 0),660,model.lines[i],
                 web ? &lv_font_montserrat_48 : &lv_font_montserrat_40,fg,LV_TEXT_ALIGN_LEFT);
            if(web) text(x+216,y+h/2+37,660,"Search and browse the web",
                         &lv_font_montserrat_32,active ? NAVY : FAINT,LV_TEXT_ALIGN_LEFT);
            text(x+904,y+h/2,84,LV_SYMBOL_RIGHT,&lv_font_montserrat_40,active ? NAVY : color,LV_TEXT_ALIGN_CENTER);
        } else {
            badge(utilities[i],x+86,y+h/2,110,color,active);
            text(x+161,y+h/2,324,model.lines[i],&lv_font_montserrat_40,fg,LV_TEXT_ALIGN_LEFT);
        }
    }
    cross(48,1161,42,FAINT);
    text(106,1182,143,"Move",&lv_font_montserrat_32,WHITE,LV_TEXT_ALIGN_LEFT);
    if(current==PAGE_HOME) {
        panel(rect(262,1142,240,80),colors->red,false);
        icon(SHUTDOWN,382,1181,58,colors->red,TILE);
    }
    for(int i=0;i<2;i++) {
        int x=554+i*264;
        box(x,1156,52,52,skin==ARCADE ? 4 : 26,i ? PEACH : MINT);
        text(x,1182,52,i ? "B" : "A",&lv_font_montserrat_32,NAVY,LV_TEXT_ALIGN_CENTER);
        text(x+67,1182,189,i ? "Back" : "Select",&lv_font_montserrat_32,WHITE,LV_TEXT_ALIGN_LEFT);
    }
}

static void settings_screen(void)
{
    static const enum icon settings[]={RADIO,BT,USB,CONSOLE,COLORS,HAND,SOUND,CELL,PAD,SHUTDOWN};
    for(int i=0;i<WB_ROWS;i++) {
        lv_area_t a=action_area(i);
        int h=lv_area_get_height(&a),x=a.x1,cy=a.y1+h/2;
        if(!visible(a.y1,h)) continue;
        bool active=model.selected==i;
        unsigned color=i==9 ? colors->red : tint(i);
        panel(a,color,active);
        badge(settings[i],x+77,cy,96,color,active);
        text(x+145,cy,335,model.lines[i],
             &lv_font_montserrat_40,active ? NAVY : WHITE,LV_TEXT_ALIGN_LEFT);
    }
}

static void toolbox_screen(void)
{
    const unsigned accents[TOOL_COLUMNS] = {SKY, MINT, LILAC};
    for (int i=0; i<TOOL_COUNT; ++i) {
        lv_area_t a=action_area(i);
        if (!visible(a.y1,lv_area_get_height(&a))) continue;
        bool active=model.selected==i;
        unsigned color=accents[i/TOOL_ROWS];
        panel(a,color,active);
        icon(toolbox[i].icon,a.x1+164,a.y1+50,66,active ? NAVY : color,active ? color : TILE);
        text(a.x1+4,a.y1+110,320,toolbox[i].label,&lv_font_montserrat_28,
             active ? NAVY : WHITE,LV_TEXT_ALIGN_CENTER);
    }
}

static void preference_screen(void)
{
    const enum icon gestures[][5]={{HAND,UP,DOWN,IN,OUT},{UP,DOWN,BACK,BACK,HAND},{BACK,BACK,HAND,TIME,TIME}};
    int group=model.gesture_page;
    if(current==PAGE_GESTURES)
        text(714,169,316,model.indicator,&lv_font_montserrat_28,MINT,LV_TEXT_ALIGN_RIGHT);
    const enum icon sounds[]={MENU,FOLDER,SOUND,PLAY,PLAY};
    for(int i=0;i<5;i++) {
        lv_area_t a=action_area(i);
        int y=a.y1+58;
        if(!visible(a.y1,116)) continue;
        bool active=model.selected==i;
        unsigned c=tint(i);
        panel(a,c,active);
        if(current==PAGE_GESTURES && ((group==1 && i==3) || (group==2 && i==1)))
            text(65,y,90,LV_SYMBOL_RIGHT,&lv_font_montserrat_40,active ? NAVY : c,LV_TEXT_ALIGN_CENTER);
        else badge(current==PAGE_SOUNDS ? sounds[i] : gestures[group][i],110,y,90,c,active);
        text(177,y,554,model.lines[i],&lv_font_montserrat_40,active ? NAVY : WHITE,LV_TEXT_ALIGN_LEFT);
        text(746,y,265,model.cards[i].tag,&lv_font_montserrat_32,active ? NAVY : c,LV_TEXT_ALIGN_RIGHT);
    }
    if(current==PAGE_GESTURES) {
        for(int i=0;i<2;i++) {
            lv_area_t a=action_area(5+i);
            panel(a,MINT,false);
            text(a.x1,974,502,model.lines[6+i],&lv_font_montserrat_32,WHITE,LV_TEXT_ALIGN_CENTER);
        }
    } else {
        text(45,960,990,model.lines[6],&lv_font_montserrat_28,FAINT,LV_TEXT_ALIGN_CENTER);
        text(45,1004,990,model.lines[7],&lv_font_montserrat_28,FAINT,LV_TEXT_ALIGN_CENTER);
    }
    text(45,1060,990,model.lines[9],&lv_font_montserrat_32,MINT,LV_TEXT_ALIGN_CENTER);
}

static void appearance_screen(void)
{
    for(int i=0;i<THEME_COUNT;i++) {
        lv_area_t a=action_area(i);
        const struct theme *option=appearance_option(i);
        if(!option) continue;
        const struct palette *p=&option->colors;
        int x=a.x1, y=a.y1, r=option->style==WAVE ? 30 : option->style==ARCADE ? 3 : 12;
        box(x,y,272,214,r,model.selected==i ? MINT : colors->edge);
        box(x+7,y+7,258,200,r,p->bg);
        for (int k=0;k<3;k++)
            box(x+23+k*50,y+37,44,76,k==0 ? r : 6,k==0 ? p->focus : k==1 ? p->blue : p->violet);
        if(i==appearance_theme()) icon(OK,x+216,y+77,55,p->focus,p->bg);
        text(x+14,y+162,244,model.lines[i],&lv_font_montserrat_40,p->fg,LV_TEXT_ALIGN_CENTER);
    }
    for(int i=THEME_PREV;i<=THEME_NEXT;i++) {
        lv_area_t a=action_area(i);
        panel(a,MINT,false);
        text(a.x1,367,74,i==THEME_PREV ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT,&lv_font_montserrat_40,SKY,LV_TEXT_ALIGN_CENTER);
    }
    const int actions[]={EXPORT_ROW,RELOAD_ROW,MOTION_ROW};
    for(int j=0;j<3;j++) {
        int i=actions[j];
        lv_area_t a=action_area(i);
        bool active=model.selected==i;
        panel(a,MINT,active);
        unsigned fg=active ? NAVY : WHITE;
        if (i==MOTION_ROW) {
            text(a.x1,524,328,"Motion",&lv_font_montserrat_28,fg,LV_TEXT_ALIGN_CENTER);
            text(a.x1,577,328,model.lines[6],&lv_font_montserrat_40,active ? NAVY : MINT,LV_TEXT_ALIGN_CENTER);
        } else {
            icon(i==EXPORT_ROW ? SAVE : RELOAD,a.x1+66,554,73,active ? NAVY : SKY,active ? MINT : TILE);
            text(a.x1+126,554,188,i==EXPORT_ROW ? "Export" : "Reload",&lv_font_montserrat_40,fg,LV_TEXT_ALIGN_LEFT);
        }
    }
    if(!appearance_wallpaper()) {
        icon(PHOTO,540,694,104,SKY,NAVY);
        text(52,772,976,"Theme background",&lv_font_montserrat_32,WHITE,LV_TEXT_ALIGN_CENTER);
    }
    panel(action_area(WALLPAPER_ROW),MINT,model.selected==WALLPAPER_ROW);
    unsigned fg=model.selected==WALLPAPER_ROW ? NAVY : WHITE;
    text(239,931,602,model.lines[3],&lv_font_montserrat_32,fg,LV_TEXT_ALIGN_CENTER);
    text(239,1012,602,"Apply wallpaper",&lv_font_montserrat_40,fg,LV_TEXT_ALIGN_CENTER);
    for(int i=WALL_PREV;i<=WALL_NEXT;i++) {
        lv_area_t a=action_area(i);
        panel(a,MINT,false);
        text(a.x1,978,173,i==WALL_PREV ? LV_SYMBOL_LEFT : LV_SYMBOL_RIGHT,&lv_font_montserrat_48,SKY,LV_TEXT_ALIGN_CENTER);
    }
    box(45,813,990,60,20,NAVY);
    text(61,844,800,model.lines[5],&lv_font_montserrat_28,WHITE,LV_TEXT_ALIGN_LEFT);
    text(866,844,149,model.lines[4],&lv_font_montserrat_28,MINT,LV_TEXT_ALIGN_RIGHT);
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
        panel(rect(x,KEY_Y0,KEY_W,KEY_H),MINT,i==4);
        text(x, KEY_Y0 + KEY_H / 2, KEY_W, labels[i], &lv_font_montserrat_32,
             i == 4 ? NAVY : WHITE, LV_TEXT_ALIGN_CENTER);
    }
}

enum { CARD_TOP = 266, CARD_STEP = 121, CARD_H = 110, KBD_TOP = 302, KBD_STEP = 148 };

static int key_columns(void) { return model.number_pad ? 3 : 8; }
static int key_pitch(void) { return 1024 / key_columns(); }

int render_game_item(int x, int y, bool keyboard)
{
    if (x < 28 || x >= 1052) return -1;
    if (keyboard) {
        int dy = y - KBD_TOP;
        int pitch = key_pitch();
        if (dy < 0 || dy >= 5 * KBD_STEP || dy % KBD_STEP >= 130 ||
            (x - 28) / pitch >= key_columns() || (x - 28) % pitch >= pitch - 10)
            return -1;
        return (dy / KBD_STEP) * key_columns() + (x - 28) / pitch;
    }
    int dy = y - CARD_TOP;
    if (dy < 0 || dy >= GAME_ROWS * CARD_STEP || dy % CARD_STEP >= CARD_H) return -1;
    return dy / CARD_STEP;
}

static unsigned icon_color(enum game_icon icon)
{
    switch (icon) {
    case GI_POWER: case GI_WARN: return PEACH;
    case GI_STAR: return GOLD;
    case GI_CPU: case GI_ROM: case GI_LAYER: return LILAC;
    case GI_PLAY: case GI_PAD: case GI_CHECK: return MINT;
    default: return SKY;
    }
}

static void decision(void)
{
    bool game=current==PAGE_QUICK;
    bool restart=model.dialog==DIALOG_RESTART || model.dialog==DIALOG_RESET_GAME;
    int yes=game ? 1 : CONFIRM_ROW;
    enum icon symbol=model.dialog==DIALOG_EXIT ? HOME : restart ? RELOAD :
        model.dialog==DIALOG_OVERWRITE ? SAVE : model.dialog==DIALOG_LOAD ? FOLDER : SHUTDOWN;
    unsigned color=restart || model.dialog==DIALOG_LOAD ? SKY : colors->red;
    if(model.selected<0) {
        icon(symbol,540,604,260,color,NAVY);
        return;
    }
    icon(symbol,540,game ? 372 : 509,game ? 154 : 254,color,NAVY);
    for(int i=0;i<=yes;i+=yes) {
        lv_area_t a=action_area(i);
        unsigned c=i ? color : MINT;
        bool active=model.selected==i;
        panel(a,c,active);
        icon(i ? symbol : CROSS,a.x1+251,a.y1+77,94,active ? NAVY : c,active ? c : TILE);
        text(a.x1+18,a.y1+163,466,i && model.dialog==DIALOG_EXIT ? "Exit game" : model.lines[i],
             &lv_font_montserrat_40,active ? NAVY : WHITE,LV_TEXT_ALIGN_CENTER);
    }
}

static void power_screen(void)
{
    const enum icon ids[]={MOON,RELOAD,SHUTDOWN};
    const unsigned colors3[]={LILAC,SKY,colors->red};
    const char *const help[]={"Wi-Fi and Bluetooth off. Tap to wake.",
                              "Reboot T113Boy and return to the launcher.",
                              "Shut down T113Boy. Use the power key to start."};
    for(int i=0;i<POWER_ACTIONS;i++) {
        lv_area_t a=action_area(i);
        bool active=model.selected==i;
        unsigned c=colors3[i];
        panel(a,c,active);
        icon(ids[i],a.x1+164,508,198,active ? NAVY : c,active ? c : TILE);
        if(active) box(a.x1+123,656,82,10,5,NAVY);
    }
    bool timer=model.selected==AUTO_SLEEP;
    text(30,788,1020,timer ? "Idle auto sleep" : model.lines[model.selected],
         &lv_font_montserrat_48,WHITE,LV_TEXT_ALIGN_CENTER);
    const char *note=timer ? "Sleep turns off Wi-Fi and Bluetooth." : help[model.selected];
    text(30,870,1020,*model.lines[5] ? model.lines[5] : note,
         &lv_font_montserrat_32,*model.lines[5] ? colors->red : FAINT,LV_TEXT_ALIGN_CENTER);
    panel(action_area(AUTO_SLEEP),MINT,timer);
    badge(TIME,112,1019,90,MINT,timer);
    text(188,1019,570,"Idle auto sleep",&lv_font_montserrat_40,timer ? NAVY : WHITE,LV_TEXT_ALIGN_LEFT);
    text(760,1019,236,model.lines[AUTO_SLEEP],&lv_font_montserrat_40,timer ? NAVY : MINT,LV_TEXT_ALIGN_RIGHT);
}

static void game_buttons(void)
{
    const enum icon icons[] = {SAVE, FOLDER, RELOAD, HOME};
    const unsigned accents[] = {LILAC, SKY, GOLD, PEACH};
    bool slots = model.game_mask >= 0;
    for (int i = slots ? GAME_SAVE : GAME_RESTART; i <= GAME_EXIT; ++i) {
        if (!model.lines[i][0]) continue;
        lv_area_t a = action_area(i);
        bool active = i == model.selected;
        bool disabled = i == GAME_LOAD && !(model.game_mask & (1 << model.game_slot));
        unsigned c = disabled ? FAINT : accents[i-GAME_SAVE];
        int y = a.y1 + lv_area_get_height(&a)/2;
        panel(a,c,active);
        int x = a.x1 + (lv_area_get_width(&a)-502)/2;
        icon(icons[i-GAME_SAVE],x+66,y,68,active ? NAVY : c,active ? c : TILE);
        text(x+121,y,358,model.lines[i],&lv_font_montserrat_32,
             active ? NAVY : disabled ? FAINT : WHITE,LV_TEXT_ALIGN_LEFT);
    }
    if (!slots) return;
    text(42,537,520,"Save slots",&lv_font_montserrat_32,WHITE,LV_TEXT_ALIGN_LEFT);
    box(904,531,12,12,6,MINT);
    text(930,537,120,"Saved",&lv_font_montserrat_28,FAINT,LV_TEXT_ALIGN_LEFT);
    for (int n = 0; n < GAME_SLOTS; ++n) {
        lv_area_t a = action_area(GAME_SLOT+n);
        bool selected = model.game_slot == n;
        bool occupied = model.game_mask & (1 << n);
        char digit[2] = {(char)('1'+n), 0};
        panel(a,model.selected == GAME_SLOT+n ? MINT : LILAC,selected);
        text(a.x1,a.y1+39,102,digit,&lv_font_montserrat_40,
             selected ? NAVY : occupied ? WHITE : FAINT,LV_TEXT_ALIGN_CENTER);
        if (occupied) box(a.x1+45,a.y1+65,12,12,6,selected ? NAVY : MINT);
    }
}

static void quick_screen(void)
{
    bool resume=model.selected==0;
    lv_area_t play=action_area(0);
    int center=(play.y1+play.y2)/2;
    panel(play,MINT,resume);
    icon(PLAY,399,center,73,resume ? NAVY : MINT,resume ? MINT : TILE);
    text(460,center+1,442,model.lines[0],&lv_font_montserrat_48,resume ? NAVY : WHITE,LV_TEXT_ALIGN_LEFT);
    for(int i=1;i<=4;i++) {
        lv_area_t a=action_area(i);
        int y=(a.y1+a.y2)/2;
        bool active=i==model.selected;
        unsigned c=i<3 ? SKY : GOLD;
        panel(a,c,active);
        icon(i%2 ? MINUS : PLUS,a.x1+87,y,82,active ? NAVY : c,active ? c : TILE);
        if(i%2) {
            int value=i==1 ? model.volume : model.brightness;
            char level[12]="--";
            if(value>=0) snprintf(level,sizeof level,"%d%%",value);
            panel(rect(218,a.y1,644,lv_area_get_height(&a)),c,false);
            icon(i==1 ? SOUND : SUN,297,y,87,c,TILE);
            text(688,y,146,level,&lv_font_montserrat_32,WHITE,LV_TEXT_ALIGN_RIGHT);
            box(369,y-12,307,24,12,NAVY);
            if(value>0) box(369,y-12,307*value/100,24,12,c);
        }
    }
    if (model.in_game) { game_buttons(); return; }
    enum icon icons[]={SLIDERS,HOME,SHUTDOWN};
    for(int i=5;i<5+shortcuts();i++) {
        lv_area_t a=action_area(i);
        int w=lv_area_get_width(&a);
        unsigned c=i==7 ? colors->red : i==6 ? SKY : LILAC;
        bool active=model.selected==i;
        panel(a,c,active);
        icon(icons[i-5],a.x1+w/2,876,108,active ? NAVY : c,active ? c : TILE);
        text(a.x1+15,970,w-30,model.lines[i],&lv_font_montserrat_32,active ? NAVY : WHITE,LV_TEXT_ALIGN_CENTER);
    }
    text(28,1071,1024,model.lines[9],&lv_font_montserrat_32,colors->red,LV_TEXT_ALIGN_CENTER);
}

static void game_icon(enum game_icon id,int y,unsigned c)
{
    static const enum icon symbols[]={PAD,STAR,TIME,CHIP,CARD,PLAY,OK,RELOAD,
        FIND,LAYERS,ALERT,BACK,RADIO,BT,CELL,USB,SHUTDOWN};
    badge(symbols[id],94,y,88,c,false);
}

static void game_cards(void)
{
    text(714, 169, 316, model.indicator, &lv_font_montserrat_28, MINT, LV_TEXT_ALIGN_RIGHT);
    if (model.keyboard) {
        int cols = key_columns(), pitch = key_pitch();
        for (int i = 0; i < cols * 5; ++i) {
            if (model.number_pad && !*model.keycaps[i]) continue;
            int x = 28 + i % cols * pitch, y = KBD_TOP + i / cols * KBD_STEP;
            bool active = model.selected == i;
            panel(rect(x,y,pitch-10,130),MINT,active);
            text(x + 6, y + 65, pitch-22, current == PAGE_GAMES ? games_key_name(i) : model.keycaps[i],
                 current == PAGE_CONNECTIONS && i >= 36 ? &lv_font_montserrat_32 : &lv_font_montserrat_40,
                 active ? NAVY : WHITE, LV_TEXT_ALIGN_CENTER);
        }
        return;
    }
    for (int i = 0; i < GAME_ROWS; i++) {
        int y = CARD_TOP + i * CARD_STEP;
        if (!visible(y, CARD_H) || !model.lines[i][0]) continue;
        const struct game_card *item = &model.cards[i];
        bool active = i == model.selected;
        unsigned color = item->unavailable ? PEACH : icon_color(item->icon);
        panel(rect(28,y,1024,CARD_H),MINT,active);
        game_icon(item->icon, y + 55, color);
        int right = 1024;
        if (*item->tag) {
            int w = 44 + lv_txt_get_width(item->tag, strlen(item->tag),
                                           &lv_font_montserrat_24, 0, LV_TEXT_FLAG_NONE);
            box(right-w, y+31, w, 48, 22, NAVY);
            text(right-w, y+55, w, item->tag, &lv_font_montserrat_24, color, LV_TEXT_ALIGN_CENTER);
            right -= w + 16;
        }
        text(155, y+36, right-155, model.lines[i], &lv_font_montserrat_40,
             active ? NAVY : WHITE, LV_TEXT_ALIGN_LEFT);
        text(155, y+79, right-155, item->detail, &lv_font_montserrat_24, active ? NAVY : FAINT, LV_TEXT_ALIGN_LEFT);
    }
}

static void battery_screen(void)
{
    const unsigned accent = model.low_battery ? PEACH : MINT;
    for (int i = 0; i < GAME_ROWS; ++i) {
        int y = 268 + 104*i;
        if (!visible(y, 96)) continue;
        panel(rect(28,y,1024,94),accent,false);
        text(60, y+47, 370, model.lines[i], &lv_font_montserrat_32, i ? FAINT : accent, LV_TEXT_ALIGN_LEFT);
        if (!i && charge >= 0) {
            box(380, y+36, 353, 22, 11, NAVY);
            box(380, y+36, charge*353/100, 22, 11, accent);
        }
        text(736, y+47, 280, model.cards[i].detail, &lv_font_montserrat_40,
             i ? WHITE : accent, LV_TEXT_ALIGN_RIGHT);
    }
    for (int i = GAME_ROWS; i < WB_ROWS; ++i)
        text(32, 1015 + (i-GAME_ROWS)*38, 1016, model.lines[i], &lv_font_montserrat_28,
             model.low_battery && i > 7 ? PEACH : SKY, LV_TEXT_ALIGN_CENTER);
}

/* Highlight runs of changed bytes without interpreting terminal input as markup. */
static void monitor_line(int row, int y, unsigned ink)
{
    if (!visible(y, 78)) return;
    const char *line = model.lines[row];
    uint64_t mask = model.highlight[row];
    for (int i = 0; i < 44 && line[i]; ) {
        int start = i;
        bool marked = (mask >> i) & 1;
        do { ++i; } while (i < 44 && line[i] && ((mask >> i) & 1) == marked);
        char span[45];
        memcpy(span, line+start, i-start);
        span[i-start] = 0;
        int x = 54 + start*22, width = (i-start)*22;
        if (marked) box(x, y+15, width, 48, 7, GOLD);
        text(x, y+39, width, span, &mono, marked ? NAVY : ink, LV_TEXT_ALIGN_LEFT);
    }
}

static void music_controls(void)
{
    panel(rect(28,264,1024,78),SKY,false);
    icon(NOTE,94,303,52,SKY,TILE);
    text(155,303,852,model.lines[0],&lv_font_montserrat_40,WHITE,LV_TEXT_ALIGN_LEFT);
    const enum icon buttons[]={PREVIOUS,model.playing ? PAUSE : PLAY,NEXT};
    for (int i=0;i<MUSIC_FIRST;i++) {
        lv_area_t a=transport(i);
        panel(a,MINT,i==1);
        icon(buttons[i],a.x1+164,a.y1+70,102,i==1 ? NAVY : SKY,i==1 ? MINT : TILE);
    }
}

static lv_color_t *canvas;
static void (*show_motion)(const struct damage *);

void render_canvas(lv_color_t *buffer, void (*show)(const struct damage *))
{
    canvas=buffer;
    show_motion=show;
}

void render_animate(uint32_t now)
{
    if(current==PAGE_SLEEP || current==PAGE_COLORS || model.image || model.loading) { motion_pause(); return; }
    /* A UI change already paints the particles over the updated scene.
     * Present it immediately and leave the next motion step to the next pass. */
    if(pending && scene) {
        lv_refr_now(NULL);
        pending=false;
        return;
    }
    lv_area_t dirty;
    if(motion_step(now,charge,model.playing,current,&dirty)) {
        if(scene && canvas && show_motion) {
            struct damage changed;
            motion_compose(canvas,scene,light,&changed);
            show_motion(&changed);
            return;
        }
        lv_obj_invalidate_area(lv_scr_act(),&dirty);
        lv_refr_now(NULL);
    }
}

static void brand_box(int x, int y, int w, int h, unsigned rgb)
{
    box(x,y,w,h,0,rgb);
}

/* Paint a complete transition before releasing the framebuffer. No timer or
 * overlay survives the handoff, even if a core starts drawing immediately. */
static void loading(void)
{
    box(0,0,WALL_W,WALL_H,0,NAVY);
    for (int y=0;y<18;y++) {
        int span=440-y*14;
        for (int side=-1;side<=1;side+=2) {
            int cy=440+side*y*22;
            for (int x=-span;x<=span;x+=44)
                box(538+x,cy,4,4,0,TILE);
        }
    }
    brand_mark(brand_box,540,420,8,NAVY,WHITE,MINT,colors->edge,colors->red);
    text(48,810,984,model.lines[0],&lv_font_montserrat_48,WHITE,LV_TEXT_ALIGN_CENTER);
    text(58,883,964,model.subtitle,&lv_font_montserrat_32,FAINT,LV_TEXT_ALIGN_CENTER);
    for (int i=-2;i<=2;i++) {
        int h=12+(2-abs(i))*9;
        box(533+26*i,1032-h/2,14,h,4,i==0 ? MINT : abs(i)==1 ? SKY : colors->edge);
    }
    text(48,1102,984,model.hint,&lv_font_montserrat_28,MINT,LV_TEXT_ALIGN_CENTER);
}

static void paint_ui(void)
{
    if (current == PAGE_SLEEP) {
        box(0, 0, 1080, 1240, 0, 0);
        return;
    }
    if (current == PAGE_COLORS) {
        static const unsigned bars[] = {0xffffff,0xffff00,0x00ffff,0x00ff00,0xff00ff,0xff0000,0x0000ff,0};
        for (int i = 0; i < 8; i++) box(i * 135, 0, 135, 1240, 0, bars[i]);
        return;
    }
    skin_backdrop(ctx,appearance_active()->backdrop,appearance_wallpaper(),current==PAGE_APPEARANCE);
    if(scene) {
        remember(*ctx->clip_area,100);
        remember(rect(0,0,WALL_W,112),35);
        remember(rect(0,1104,WALL_W,136),35);
    } else motion_draw(ctx,NULL);
    if (current!=PAGE_HOME && current!=PAGE_UTILITIES && visible(120,132) &&
        (appearance_wallpaper() || appearance_active()->backdrop==ARCADE)) {
        lv_draw_rect_dsc_t shade;
        lv_draw_rect_dsc_init(&shade);
        shade.bg_color=lv_color_hex(NAVY);
        shade.bg_opa=LV_OPA_50;
        shade.radius=12;
        lv_area_t header=rect(28,197,1024,51);
        if (*model.subtitle) lv_draw_rect(ctx,&shade,&header);
        if (*model.indicator) {
            header=rect(699,141,353,53);
            lv_draw_rect(ctx,&shade,&header);
        }
    }

    status();
    text(42, 168, *model.indicator ? 676 : 956, model.title, &lv_font_montserrat_48, WHITE, LV_TEXT_ALIGN_LEFT);
    if (current == PAGE_HOME || current == PAGE_UTILITIES) {
        home_screen();
        return;
    }
    text(44, 221, 994, model.subtitle, &lv_font_montserrat_28, SKY, LV_TEXT_ALIGN_LEFT);
    if (model.dialog) decision();
    else if (current==PAGE_POWER) power_screen();
    else if (current==PAGE_QUICK) quick_screen();
    else if (current==PAGE_SETTINGS) settings_screen();
    else if (current==PAGE_TOOLS) toolbox_screen();
    else if (current==PAGE_APPEARANCE) appearance_screen();
    else if (current==PAGE_GESTURES || current==PAGE_SOUNDS) preference_screen();
    else if (model.image) {
        lv_img_dsc_t img = {.header = {.cf=LV_IMG_CF_TRUE_COLOR,.w=model.width,.h=model.height},
            .data_size=model.width*model.height*2,.data=(const uint8_t *)model.image};
        int x = (1080-model.width)/2, y = 675-model.height/2;
        lv_area_t rect = {x,y,x+model.width-1,y+model.height-1};
        lv_draw_img_dsc_t desc;
        lv_draw_img_dsc_init(&desc);
        lv_draw_img(ctx,&desc,&rect,&img);
    } else if (current == PAGE_GAMES || current == PAGE_CONNECTIONS) game_cards();
    else if (current == PAGE_BATTERY) battery_screen();
    else {
        if (model.music) music_controls();
        if (model.chart.visible) chart_draw(ctx, &model.chart, colors);
        int first = model.chart.visible ? 8 : model.music ? MUSIC_FIRST : 0;
        for (int i = first; i < WB_ROWS; i++) {
            int y = ROW_Y + 34 + ROW_H * i;
            if (!visible(y, 80)) continue;
            bool active = i == model.selected;
            unsigned ink = active ? NAVY : i == 9 && model.selected < 0 ? SKY : WHITE;
            if (model.lines[i][0] || active) panel(rect(28,y,1024,78),MINT,active);
            if (model.highlight[i]) monitor_line(i, y, ink);
            else if (model.lines[i][0] && (current==PAGE_CONTROLLER || current==PAGE_LOGS ||
                     current==PAGE_UTILITY || current==PAGE_BUTTONS)) {
                enum icon mark=current==PAGE_LOGS ? DOCUMENT : current==PAGE_UTILITY ? FOLDER : PAD;
                if(model.music) mark=model.track==i ? SOUND : NOTE;
                if(current==PAGE_CONTROLLER && !model.highlight[1] && model.selected>=0 && i<8) {
                    const enum icon actions[]={PAD,OK,BACK,PLAY,MENU,SLIDERS,RELOAD,SAVE};
                    mark=actions[i];
                }
                icon(mark,94,y+39,56,active ? NAVY : SKY,active ? MINT : TILE);
                text(155,y+39,852,model.lines[i],&lv_font_montserrat_32,ink,LV_TEXT_ALIGN_LEFT);
            }
            else text(54, y + 39, 972, model.lines[i], current == PAGE_UTILITY ? &lv_font_montserrat_32 : &mono, ink, LV_TEXT_ALIGN_LEFT);
        }
    }
    if (model.dialog && model.selected<0) return;
    if (has_touch)
        touch_footer();
    else
        text(32, 1182, 1016, model.hint, &lv_font_montserrat_32, FAINT, LV_TEXT_ALIGN_CENTER);
}

static void paint(lv_event_t *ev)
{
    ctx=lv_event_get_draw_ctx(ev);
    if(model.loading) { loading(); return; }
    if(!scene) { paint_ui(); return; }
    if(pending) paint_ui();
    const lv_area_t *clip=ctx->clip_area;
    int w=lv_area_get_width(clip);
    for(int y=clip->y1;y<=clip->y2;y++) {
        int offset=y*WALL_W+clip->x1;
        lv_color_t *line=(lv_color_t *)ctx->buf+(y-ctx->buf_area->y1)*lv_area_get_width(ctx->buf_area)
                         +clip->x1-ctx->buf_area->x1;
        if(pending) {
            for(int i=0;i<w;i++)
                if(scene[offset+i].full!=line[i].full) light[offset+i]=0;
            memcpy(scene+offset,line,w*sizeof(*line));
        } else memcpy(line,scene+offset,w*sizeof(*line));
    }
    motion_draw(ctx,light);
}

void render_free(void)
{
    free(scene);
    free(light);
    scene=NULL;
    light=NULL;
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
    lv_obj_remove_event_cb(screen,paint);
    lv_obj_add_event_cb(screen, paint, LV_EVENT_DRAW_MAIN, NULL);
}

void render_view(enum page page, const struct view *v, int battery)
{
    lv_obj_t *screen = lv_scr_act();
    pending=true;
    bool animated=appearance_motion() && page!=PAGE_COLORS && page!=PAGE_SLEEP && !v->image;
    if(animated && !scene) {
        scene=malloc(WALL_W*WALL_H*sizeof(*scene));
        light=malloc(WALL_W*WALL_H);
        if(!scene || !light) render_free();
        else lv_obj_invalidate(screen);
    } else if(!animated && scene) render_free();
    int theme=appearance_active()->style;
    bool changed=(int)skin!=theme;
    skin=theme;
    colors=&appearance_active()->colors;
    if(changed || page==PAGE_APPEARANCE) lv_obj_set_style_bg_color(screen,lv_color_hex(NAVY),0);
    if (v->loading || model.loading || changed || page==PAGE_APPEARANCE || v->dialog!=model.dialog || page != current || v->image != model.image || model.keyboard != v->keyboard ||
        model.chart.visible != v->chart.visible ||
        model.low_battery != v->low_battery || model.music!=v->music ||
        (v->music && (model.playing!=v->playing || model.track!=v->track || strcmp(model.lines[0],v->lines[0]))) ||
        model.number_pad != v->number_pad || memcmp(model.keycaps, v->keycaps, sizeof(v->keycaps)) ||
        strcmp(model.indicator, v->indicator) || strcmp(model.title, v->title) ||
        strcmp(model.subtitle, v->subtitle) || strcmp(model.hint, v->hint)) {
        lv_obj_invalidate(screen);
    } else if (page==PAGE_GESTURES || page==PAGE_SOUNDS) {
        for (int i=0;i<5;i++) {
            if ((model.selected==i)==(v->selected==i) &&
                !strcmp(model.cards[i].tag,v->cards[i].tag)) continue;
            lv_area_t a=action_area(i);
            lv_obj_invalidate_area(screen,&a);
        }
        if(strcmp(model.lines[9],v->lines[9])) {
            lv_area_t a=rect(28,1028,1024,70);
            lv_obj_invalidate_area(screen,&a);
        }
    } else if (page==PAGE_POWER || page==PAGE_QUICK || page==PAGE_SETTINGS || page==PAGE_TOOLS) {
        if(model.in_game!=v->in_game ||
           model.game_mask!=v->game_mask || model.game_slot!=v->game_slot ||
           memcmp(v->lines,model.lines,sizeof(v->lines)))
            lv_obj_invalidate(screen);
        else if (model.selected!=v->selected) {
            if (page==PAGE_POWER && !v->dialog) {
                lv_area_t caption=rect(28,760,1024,305);
                lv_obj_invalidate_area(screen,&caption);
            }
            lv_area_t a=action_area(model.selected), b=action_area(v->selected);
            lv_obj_invalidate_area(screen,&a);
            lv_obj_invalidate_area(screen,&b);
        }
        if (page==PAGE_QUICK && !v->dialog && (v->brightness!=model.brightness || v->volume!=model.volume)) {
            lv_area_t top=action_area(1), bottom=action_area(3);
            lv_area_t meters=rect(218,top.y1,644,bottom.y2-top.y1+1);
            lv_obj_invalidate_area(screen,&meters);
        }
    } else if (page == PAGE_BATTERY) {
        if (memcmp(model.cards, v->cards, sizeof(v->cards)) || memcmp(model.lines, v->lines, sizeof(v->lines)))
            lv_obj_invalidate(screen);
    } else if (page == PAGE_GAMES || page == PAGE_CONNECTIONS) {
        int cols = key_columns(), pitch = key_pitch();
        for (int i = 0; i < (v->keyboard ? cols * 5 : GAME_ROWS); i++) {
            if ((model.selected == i) == (v->selected == i) &&
                (v->keyboard || (!strcmp(model.lines[i], v->lines[i]) &&
                  !memcmp(&model.cards[i], &v->cards[i], sizeof(v->cards[i]))))) continue;
            int y = v->keyboard ? KBD_TOP + i/cols*KBD_STEP : CARD_TOP + i*CARD_STEP;
            int x = v->keyboard ? 28 + (i%cols)*pitch : 28;
            lv_area_t area = {x, y, v->keyboard ? x+pitch-11 : 1051, y+(v->keyboard ? 129 : CARD_H-1)};
            lv_obj_invalidate_area(screen, &area);
        }
    } else {
        if (v->chart.visible) chart_invalidate(screen,&model.chart,&v->chart);
        for (int i = v->chart.visible ? 8 : 0; i < ((page == PAGE_HOME || page == PAGE_UTILITIES) ? tile_count(page) : WB_ROWS); i++) {
            if ((model.selected == i) == (v->selected == i) && model.highlight[i] == v->highlight[i] &&
                !strcmp(model.lines[i], v->lines[i]))
                continue;
            int y = ROW_Y + 34 + i * ROW_H;
            lv_area_t area = (page == PAGE_HOME || page == PAGE_UTILITIES) ? tile_area(i) : (lv_area_t){28, y, 1051, y + 79};
            lv_obj_invalidate_area(screen, &area);
        }
    }
    if (v->volume != model.volume || charge != battery ||
        v->controller_battery != model.controller_battery) {
        lv_area_t bar = {360, 28, 1040, 102};
        lv_obj_invalidate_area(screen, &bar);
    }
    current = page;
    charge = battery;
    model = *v;
}
