#ifndef WB_DAMAGE_H
#define WB_DAMAGE_H

#include "appearance.h"
#include "lvgl.h"
#include <stdint.h>
#include <string.h>

/* One bit per 32 x 16 block. A falling trail usually touches just one
 * or two columns. Coalesce adjacent blocks before copying RGB565 rows. */
enum { BLOCK_W=32, BLOCK_H=16, BLOCK_ROWS=(WALL_H+BLOCK_H-1)/BLOCK_H };
_Static_assert(WALL_W < 64 * BLOCK_W, "damage map too narrow");
struct damage { uint64_t row[BLOCK_ROWS]; };

static inline void damage_add(struct damage *d, const lv_area_t *area)
{
    int left=LV_MAX(0,area->x1), right=LV_MIN(WALL_W-1,area->x2);
    int top=LV_MAX(0,area->y1), bottom=LV_MIN(WALL_H-1,area->y2);
    if(left>right || top>bottom) return;
    uint64_t bits=(UINT64_MAX << (left/BLOCK_W)) & (UINT64_MAX >> (63-right/BLOCK_W));
    for(int i=top/BLOCK_H;i<=bottom/BLOCK_H;i++) d->row[i]|=bits;
}

static inline void damage_merge(struct damage *dst, const struct damage *other)
{
    for(int i=0;i<BLOCK_ROWS;i++) dst->row[i]|=other->row[i];
}

static inline void damage_copy(uint8_t *dst, size_t stride, const lv_color_t *src,
                               const struct damage *d)
{
    for(int i=0;i<BLOCK_ROWS;) {
        int first=i++;
        uint64_t bits=d->row[first];
        while(i<BLOCK_ROWS && d->row[i]==bits) ++i;
        int y=first*BLOCK_H, end=LV_MIN(i*BLOCK_H,WALL_H);
        while(bits) {
            int start=__builtin_ctzll(bits);
            int stop=start+__builtin_ctzll(~(bits>>start));
            int x=start*BLOCK_W, right=LV_MIN(stop*BLOCK_W,WALL_W);
            size_t bytes=(right-x)*sizeof(*src);
            if(bytes==stride && right-x==WALL_W)
                memcpy(dst+y*stride,src+y*WALL_W,bytes*(end-y));
            else for(int j=y;j<end;j++)
                memcpy(dst+j*stride+x*sizeof(*src),src+j*WALL_W+x,bytes);
            bits &= UINT64_MAX << stop;
        }
    }
}
#endif
