#include "motion.h"
#include "appearance.h"
#include "formula.h"
#include "damage.h"
#include <string.h>
#include <time.h>

struct particle {
    int x,y,vx,vy,alpha;
    unsigned sprite[12];
};
static struct particle particles[64];
static struct animation rules;
static uint32_t deadline,seed;
static unsigned remainder, rate;
static uint32_t last_input;
static bool activity;

int motion_wait(uint32_t now,int limit)
{
    if(!rules.count || !appearance_motion()) return limit;
    int32_t left=(int32_t)(deadline-now);
    return left<=0 ? 0 : LV_MIN(left,limit);
}
static int pulse,tick;

void motion_input(void) { pulse=100; activity=true; }
void motion_pause(void) { rules.count=0; }

static unsigned roll(unsigned limit)
{
    seed=seed*1664525u+1013904223u;
    return (seed>>8)%limit;
}

static int evaluate(const char *code,const struct signals *s,int lo,int hi)
{
    int v=0;
    formula(code,s,&v);
    return LV_MIN(hi,LV_MAX(lo,v));
}

bool motion_step(uint32_t now,int battery,bool playing,enum page page,lv_area_t *dirty)
{
    if(!appearance_motion()) { rules.count=0; return false; }
    const struct animation *a=&appearance_active()->animation;
    bool init=memcmp(&rules,a,sizeof rules)!=0;
    if(init || activity) {
        last_input=now;
        activity=false;
    }
    /* Keep menu input and the sleep timer independent of the wallpaper.
     * Resume immediately on input, even midway through a long idle frame. */
    unsigned fps=a->fps;
    if(now-last_input>=10000u && fps>5) fps=5;
    if(init || rate!=fps) {
        rate=fps;
        deadline=now;
        remainder=0;
    }
    if(!init && (int32_t)(now-deadline)<0) return false;
    /* Keep 33/33/34 ms cadence at 30 Hz, including rendering time.
     * After a slow transition start fresh instead of replaying missed ticks. */
    if(now-deadline>=1000u/rate) {
        deadline=now;
        remainder=0;
    }
    remainder+=1000;
    deadline+=remainder/rate;
    remainder%=rate;
    if(init) {
        rules=*a;
        seed=now^(uint32_t)time(NULL);
        tick=0;
    }
    time_t clock=time(NULL);
    const struct tm *local=localtime(&clock);
    struct signals s={.tick=tick,.input=pulse,.hour=local ? local->tm_hour : 12,
                      .music=playing,.battery=battery,.page=page};
    int cells=a->grid*a->grid;
    for(int i=0;i<a->count;i++) {
        struct particle *p=&particles[i];
        s.index=i;
        s.random=roll(100);
        p->vx=evaluate(a->dx,&s,-48,48);
        p->vy=evaluate(a->dy,&s,-48,48);
        p->alpha=evaluate(a->opacity,&s,0,100);
        int change=evaluate(a->change,&s,0,100);
        int margin=a->size*a->trail;
        if(init) {
            p->x=roll(a->width);
            p->y=roll(a->height);
        } else {
            p->x+=p->vx;
            p->y+=p->vy;
            if(p->x < -margin || p->x > a->width+margin) {
                p->x=p->vx>0 ? -a->size : a->width;
                p->y=roll(a->height);
            }
            if(p->y < -margin || p->y > a->height+margin) {
                p->y=p->vy>0 ? -a->size : a->height;
                p->x=roll(a->width);
            }
        }
        for(int j=0;j<a->trail;j++)
            if(init || (int)roll(100)<change) p->sprite[j]=roll(cells);
    }
    tick=(tick+1)%32768;
    pulse=LV_MAX(0,pulse-12);
    *dirty=(lv_area_t){a->x,a->y,a->x+a->width-1,a->y+a->height-1};
    return true;
}

/* Restore both the old and new sprite footprints before blending, including
 * a trail's previous direction when the theme changes velocity. */
void motion_compose(lv_color_t *canvas, const lv_color_t *scene,
                    const uint8_t *mask, struct damage *changed)
{
    static struct damage previous;
    struct damage next={0};
    const struct animation *a=&rules;
    lv_area_t screen={0,0,WALL_W-1,WALL_H-1};
    lv_area_t bounds={a->x,a->y,a->x+a->width-1,a->y+a->height-1};
    for(int i=0;i<a->count;i++) {
        const struct particle *p=&particles[i];
        int speed=LV_MAX(1,LV_MAX(LV_ABS(p->vx),LV_ABS(p->vy)));
        int dx=(a->trail-1)*p->vx*a->size/speed, dy=(a->trail-1)*p->vy*a->size/speed;
        int x=a->x+p->x, y=a->y+p->y;
        lv_area_t span={x-LV_MAX(dx,0),y-LV_MAX(dy,0),
                        x-LV_MIN(dx,0)+a->size-1,y-LV_MIN(dy,0)+a->size-1}, clip;
        if(_lv_area_intersect(&clip,&bounds,&span)) damage_add(&next,&clip);
    }
    *changed=next;
    damage_merge(changed,&previous);
    previous=next;
    damage_copy((uint8_t *)canvas,WALL_W*sizeof(*canvas),scene,changed);
    lv_draw_ctx_t frame={.buf=canvas,.buf_area=&screen,.clip_area=&bounds};
    motion_draw(&frame,mask);
}

/* Draw only the intersection of the animation, sprite and clipping area. */
void motion_draw(lv_draw_ctx_t *ctx,const uint8_t *mask)
{
    if(!appearance_motion() || !rules.count ||
       memcmp(&rules,&appearance_active()->animation,sizeof rules)) return;
    const struct icon_image *atlas=appearance_icon(PARTICLES);
    const struct animation *a=&rules;
    lv_area_t bounds={a->x,a->y,a->x+a->width-1,a->y+a->height-1},clip;
    if(!_lv_area_intersect(&clip,&bounds,ctx->clip_area)) return;
    int cell=atlas->size/a->grid;
    int sample[48];
    for(int i=0;i<a->size;i++) sample[i]=i*cell/a->size;
    for(int i=0;i<a->count;i++) {
        const struct particle *p=&particles[i];
        int speed=LV_MAX(1,LV_MAX(LV_ABS(p->vx),LV_ABS(p->vy)));
        for(int j=a->trail-1;j>=0;j--) {
            int y=a->y+p->y-j*p->vy*a->size/speed;
            if(y>clip.y2 || y+a->size<=clip.y1) continue;
            int x=a->x+p->x-j*p->vx*a->size/speed;
            if(x>clip.x2 || x+a->size<=clip.x1) continue;
            int alpha=p->alpha*(a->trail-j)/a->trail;
            int sx=p->sprite[j]%a->grid*cell, sy=p->sprite[j]/a->grid*cell;
            for(int v=LV_MAX(y,clip.y1);v<=clip.y2 && v<y+a->size;v++) {
                lv_color_t *row=(lv_color_t *)ctx->buf+(v-ctx->buf_area->y1)*lv_area_get_width(ctx->buf_area);
                int offset=(sy+sample[v-y])*atlas->size+sx;
                for(int u=LV_MAX(x,clip.x1);u<=clip.x2 && u<x+a->size;u++) {
                    const unsigned char *c=atlas->rgba+4*(offset+sample[u-x]);
                    if(c[3]) {
                        int light=mask ? mask[v*WALL_W+u] : 100;
                        if(!light) continue;
                        lv_color_t *dst=row+u-ctx->buf_area->x1;
                        *dst=lv_color_mix(lv_color_make(c[0],c[1],c[2]),*dst,c[3]*alpha*light/10000);
                    }
                }
            }
        }
    }
}
