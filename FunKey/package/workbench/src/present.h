#ifndef WB_PRESENT_H
#define WB_PRESENT_H

#include "damage.h"
#include <linux/fb.h>
#include <stdbool.h>
#include <string.h>
#include <sys/ioctl.h>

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

/* SDL can start drawing at offset zero even if a previous pan failed.
 * Recheck the hardware independently of the rendering fallback. Never
 * pan a single-page, cropped or otherwise incompatible framebuffer. */
static bool present_handoff(int fd, const struct fb_var_screeninfo *mode,
                            const struct fb_fix_screeninfo *fix, uint8_t *mapping,
                            const lv_color_t *canvas)
{
    if (!two_pages(mode, fix)) return true;
    struct fb_var_screeninfo current;
    if (!mode->yoffset && !ioctl(fd, FBIOGET_VSCREENINFO, &current) &&
        !current.xoffset && !current.yoffset) return true;

    const lv_area_t full = {0, 0, WALL_W-1, WALL_H-1};
    struct damage copy = {0};
    damage_add(&copy, &full);
    damage_copy(mapping, fix->line_length, canvas, &copy);
    for (int attempt = 0; attempt < 2; ++attempt) {
        struct fb_var_screeninfo pan = *mode;
        pan.yoffset = 0;
        if (!ioctl(fd, FBIOPAN_DISPLAY, &pan) &&
            !ioctl(fd, FBIOGET_VSCREENINFO, &current) &&
            !current.xoffset && !current.yoffset) return true;
    }
    return false;
}
#endif
