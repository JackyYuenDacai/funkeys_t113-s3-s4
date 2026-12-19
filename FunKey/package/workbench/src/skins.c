/* Procedural artwork for the native 16-bit LVGL software draw strip.
 * All writes are clipped to the current dirty area, including partial tiles. */
#include "skins.h"
#include "appearance.h"
#include <string.h>
#include <stdlib.h>

static lv_color_t *at(lv_draw_ctx_t *ctx, int x, int y)
{
    const lv_area_t *b=ctx->buf_area;
    return (lv_color_t *)ctx->buf + (y-b->y1)*lv_area_get_width(b) + x-b->x1;
}

static unsigned mix(unsigned a, unsigned b, int t)
{
    if (t<0) return a;
    if (t>256) return b;
    unsigned n=256-t;
    return ((((a&0xff00ff)*n+(b&0xff00ff)*t)>>8)&0xff00ff) |
           ((((a&0xff00)*n+(b&0xff00)*t)>>8)&0xff00);
}

/* Render a tiny landscape once, then expand each texel to a 4x4 block.
 * The skyline is visible between the status line and the first cards. */
static lv_color_t skyline[72][270];
static void landscape(void)
{
    static bool ready;
    if (ready) return;
    ready=true;
    for(int y=0;y<72;y++) for(int x=0;x<270;x++) {
        int v=y+((x^y)&1);
        unsigned c=v<30 ? mix(0x120f32,0x302068,v*8) :
                   v<48 ? mix(0x302068,0xc44b99,(v-30)*14) :
                          mix(0xc44b99,0xffaa69,(v-48)*16);
        if (x<142) c=mix(0x160f35,c,x*2-90);
        int dx=x-201,dy=y-41;
        if(dx*dx+dy*dy<=17*17 && (dy<3 || y%4!=0))
            c=mix(0xffee93,0xff6b68,(dy+17)*7);
        if(x>118 && y>6 && y<40 && (x*191+y*67)%431==0) c=0xffeabb;
        if((abs(x-148)+abs(y-33)<3 && (x==148 || y==33)) ||
           (abs(x-236)+abs(y-22)<3 && (x==236 || y==22))) c=0xffffff;
        if(x>105) {
            int peak=abs(x-159), right=abs(x-251);
            int ridge=LV_MIN(39+peak*2/3,34+right*3/4)+(x/3)%3;
            if(y>=ridge) c=y<ridge+2 ? 0xe38ccd : (x<159 || (x<251 && x>201)) ? 0x59419a:0x372372;
            if(y>=54+lv_trigo_sin(x*5%360)*6/32768+x%3) c=0x332466;
            if(y>=60+lv_trigo_sin(x*3%360)*4/32768) c=0x20174c;
            int tree=x/10, tx=abs(x%10-5), ty=y-45-(tree*13%14);
            if ((x<183 || x>224) && ty>=0 && ty<21 &&
                (tx==0 || tx<=ty/5+ty%5/3)) c=0x140f34;
        }
        if(y>=65) c=mix(0x140f34,0x130e32,(y-65)*40);
        skyline[y][x]=lv_color_hex(c);
    }
}

void skin_backdrop(lv_draw_ctx_t *ctx, enum skin skin, const uint16_t *image, bool preview)
{
    const lv_area_t *a=ctx->clip_area;
    if(skin==ARCADE && !image) landscape();
    for(int y=a->y1;y<=a->y2;y++) {
        lv_color_t *line=at(ctx,a->x1,y);
        if(skin==FLAT && !image) {
            lv_color_t col=lv_color_hex(appearance_active()->colors.bg);
            for(int x=a->x1;x<=a->x2;x++) *line++=col;
            continue;
        }
        if(image) {
            const uint16_t *p=image+y*WALL_W+a->x1;
            int n=lv_area_get_width(a);
            if(preview && y>=642 && y<848) memcpy(line,p,n*sizeof(*p));
            else {
                lv_color_t shade=lv_color_hex(appearance_active()->colors.bg);
                for(int i=0;i<n;i++) {
                    int x=a->x1+i;
                    unsigned opacity=y<108 || y>1100 ? 64 : y<264 && x<550 ? 90 : 190;
                    line[i]=lv_color_mix((lv_color_t){.full=p[i]},shade,opacity);
                }
            }
        } else if(skin==ARCADE) {
            for(int x=a->x1;x<=a->x2;x++)
                *line++=y<288 ? skyline[y/4][x/4] : lv_color_hex(0x130e32);
        } else if(skin==POCKET) {
            for(int x=a->x1;x<=a->x2;x++)
                *line++=lv_color_hex((x%5==4 || y%5==4) ? 0xc1d489 : 0xd4e599);
        } else {
            unsigned base=mix(0x091632,0x123366,y/4);
            for(int x=a->x1;x<=a->x2;x+=4) {
                int a1=lv_trigo_sin((x/4+310)%360);
                int a2=lv_trigo_sin((x/3+80)%360);
                int p=y-211-a1*77/32768, q=y-235-a2*70/32768;
                unsigned c=mix(base,0x2655a4,x/6);
                if (p>=0) c=mix(0x4377cf,c,p*2);
                if (q>=0) c=mix(0x207ca6,c,q*2);
                if (p>=0 && p<2) c=0x75b5f4;
                if (q>=0 && q<2) c=0x63dedb;
                if (x<560) c=mix(base,c,x/2-42);
                if (y>350) c=mix(c,0x08152e,(y-350)/3);
                int n=LV_MIN(4,a->x2-x+1);
                lv_color_t col=lv_color_hex(c);
                for(int i=0;i<n;i++) *line++=col;
            }
        }
    }
}

/* Theme-supplied printable ASCII in a 10 x 10 grid of 48px cells.
 * Keep a common baseline and fall back for non-ASCII labels and LVGL symbols. */
bool atlas_label(lv_draw_ctx_t *ctx,int x,int cy,int width,const char *s,
                 unsigned ink,lv_text_align_t align,int height)
{
    const struct icon_image *font=appearance_icon(FONT_SHEET);
    int count=strlen(s);
    if(!count || font->size!=480 || !font->rgba) return false;
    for(int i=0;i<count;i++) if(s[i]<32 || s[i]>126) return false;
    int step=LV_MIN(height*2/3,width/count);
    if(step<13) return false;
    int h=step*3/2, top=cy-h/2;
    int gap=width-count*step;
    x+=align==LV_TEXT_ALIGN_CENTER ? gap/2 : align==LV_TEXT_ALIGN_RIGHT ? gap : 0;
    const lv_area_t *a=ctx->clip_area;
    lv_color_t fg=lv_color_hex(ink);
    for(int y=LV_MAX(top,a->y1);y<=a->y2 && y<top+h;y++) {
        int sy=(y-top)*48/h;
        for(int i=0;i<count;i++) {
            int left=x+i*step, id=s[i]-32;
            if(id==0 || left+step<=a->x1 || left>a->x2) continue;
            const unsigned char *row=font->rgba+4*((id/10*48+sy)*480+id%10*48+8)+3;
            for(int j=LV_MAX(left,a->x1);j<=a->x2 && j<left+step;j++) {
                unsigned opacity=row[4*((j-left)*32/step)];
                if(opacity) {
                    lv_color_t *dst=at(ctx,j,y);
                    *dst=lv_color_mix(fg,*dst,opacity);
                }
            }
        }
    }
    return true;
}

/* Original 5x7 capitals for short menu legends. Fall back to the normal
 * font for user strings and any unsupported character. */
static const char alphabet[]="ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -+./?!%:";
static const uint8_t letters[][7]={
 {14,17,17,31,17,17,17},{30,17,17,30,17,17,30},{15,16,16,16,16,16,15},
 {30,17,17,17,17,17,30},{31,16,16,30,16,16,31},{31,16,16,30,16,16,16},
 {15,16,16,23,17,17,15},{17,17,17,31,17,17,17},{31,4,4,4,4,4,31},
 {7,2,2,2,2,18,12},{17,18,20,24,20,18,17},{16,16,16,16,16,16,31},
 {17,27,21,21,17,17,17},{17,25,25,21,19,19,17},{14,17,17,17,17,17,14},
 {30,17,17,30,16,16,16},{14,17,17,17,21,18,13},{30,17,17,30,20,18,17},
 {15,16,16,14,1,1,30},{31,4,4,4,4,4,4},{17,17,17,17,17,17,14},
 {17,17,17,17,17,10,4},{17,17,17,21,21,27,17},{17,17,10,4,10,17,17},
 {17,17,10,4,4,4,4},{31,1,2,4,8,16,31},{14,17,19,21,25,17,14},
 {4,12,4,4,4,4,14},{30,1,1,14,16,16,31},{30,1,1,14,1,1,30},
 {2,6,10,18,31,2,2},{31,16,16,30,1,1,30},{14,16,16,30,17,17,14},
 {31,1,2,4,8,8,8},{14,17,17,14,17,17,14},{14,17,17,15,1,1,14},
 {0},{0,0,0,31,0,0,0},{0,4,4,31,4,4,0},{0,0,0,0,0,6,6},
 {1,1,2,4,8,16,16},{14,17,1,6,4,0,4},{4,4,4,4,4,0,4},
 {25,26,2,4,8,11,19},{0,4,4,0,4,4,0}
};

bool pixel_label(lv_draw_ctx_t *ctx,int x,int cy,int width,const char *s,
                 unsigned ink,lv_text_align_t align,int scale)
{
    int ids[48], n=strlen(s);
    if (!n || n>48) return false;
    scale=LV_MIN(scale,width/(6*n-1));
    if (scale<3) return false;
    for(int i=0;i<n;i++) {
        char c=s[i];
        const char *p=strchr(alphabet,c>='a' && c<='z' ? c-32 : c);
        if(!p) return false;
        ids[i]=p-alphabet;
    }
    int gap=width-(6*n-1)*scale;
    x+=align==LV_TEXT_ALIGN_CENTER ? gap/2 : align==LV_TEXT_ALIGN_RIGHT ? gap : 0;
    const lv_area_t *a=ctx->clip_area;
    int top=cy-7*scale/2;
    for(int y=LV_MAX(top,a->y1);y<=a->y2 && y<top+7*scale;y++) {
        for(int i=0;i<n;i++) {
            unsigned bits=letters[ids[i]][(y-top)/scale];
            for(int k=0;k<5;k++) if(bits & (16>>k)) {
                int left=x+(6*i+k)*scale;
                for(int j=LV_MAX(left,a->x1);j<=a->x2 && j<left+scale;j++)
                    *at(ctx,j,y)=lv_color_hex(ink);
            }
        }
    }
    return true;
}

/* Export the built-in scenery as a real editable PNG even when the user
 * has not supplied a picture. Only allocate a full frame for this operation. */
uint16_t *skin_snapshot(enum skin style)
{
    uint16_t *data=malloc(WALL_W*WALL_H*sizeof(*data));
    if(!data) return NULL;
    lv_area_t area={0,0,WALL_W-1,WALL_H-1};
    lv_draw_ctx_t draw={.buf=data,.buf_area=&area,.clip_area=&area};
    skin_backdrop(&draw,style,NULL,false);
    return data;
}
