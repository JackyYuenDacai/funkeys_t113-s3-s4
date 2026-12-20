#ifndef WB_PRESENT_H
#define WB_PRESENT_H

#include "damage.h"
#include <linux/fb.h>
#include <stdbool.h>
#include <string.h>

struct presentation {
    struct damage dirty, previous;
    bool flip;
};

static bool two_pages(const struct fb_var_screeninfo *v, const struct fb_fix_screeninfo *f)
{
    return v->xres && v->yres && !v->xoffset && v->xres_virtual == v->xres &&
        (v->yoffset == 0 || v->yoffset == v->yres) && v->yres <= v->yres_virtual / 2 &&
        f->ypanstep && !(v->yres % f->ypanstep) &&
        f->line_length >= v->xres * sizeof(lv_color_t) &&
        (uint64_t)f->line_length * v->yres <= f->smem_len / 2;
}

/* The hidden page trails the front by one frame. Bring forward its missing
 * changes from the complete RAM canvas, avoiding any framebuffer reads. */
static void present_begin(struct presentation *p, bool flip)
{
    *p = (struct presentation){.flip = flip};
    const lv_area_t full = {0, 0, WALL_W-1, WALL_H-1};
    damage_add(&p->previous, &full);
}

static void present_damage(struct presentation *p, struct damage *copy)
{
    *copy = p->dirty;
    if (p->flip) damage_merge(copy, &p->previous);
    p->previous = p->dirty;
    memset(&p->dirty, 0, sizeof p->dirty);
}
#endif
