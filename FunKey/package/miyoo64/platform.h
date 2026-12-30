/* Included in the private SDL 1.2 video backend, never the system SDL. */
#include <arm_neon.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "SDL_timer.h"
#include <sys/mman.h>
#include <unistd.h>
#include "gamepad.h"
#include "port_menu.h"

static struct {
    int fd;
    struct fb_var_screeninfo mode;
    uint16_t *pages;
    unsigned pitch, front, width, height, dirty;
} panel = {.fd = -1};

static int panel_init(void)
{
    struct fb_fix_screeninfo f;
    struct fb_var_screeninfo *v = &panel.mode;
    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    if (ioctl(fd, FBIOGET_FSCREENINFO, &f) || ioctl(fd, FBIOGET_VSCREENINFO, v) ||
        v->xres != 1080 || v->yres != 1240 || v->xoffset ||
        (v->yoffset && v->yoffset != v->yres) || v->yres_virtual < 2*v->yres ||
        f.line_length != 2*v->xres || f.smem_len < 2*v->yres*f.line_length ||
        v->bits_per_pixel != 16 || v->red.offset != 11 || v->green.offset != 5 ||
        v->blue.offset || !f.ypanstep) goto fail;
    panel.pages = mmap(NULL, 2*v->yres*f.line_length, PROT_READ|PROT_WRITE, MAP_SHARED, fd, 0);
    if (panel.pages == MAP_FAILED) goto fail;
    panel.fd = fd;
    panel.front = v->yoffset / v->yres;
    panel.pitch = f.line_length/2;
    return 0;
fail:
    close(fd);
    return -1;
}

/* SDL's 32-bit surface is XRGB8888. Keep the two CPU cores free for the
 * port renderer by using NEON for packing and the T113 DE for scaling. */
static void panel_present(SDL_Surface *s)
{
    if (!s || !s->pixels || s->w <= 0 || s->h <= 0 ||
        (s->format->BytesPerPixel != 2 && s->format->BytesPerPixel != 4)) return;
    if (panel.fd < 0 && panel_init()) return;
    struct fb_var_screeninfo pan = panel.mode;
    unsigned w = s->w, h = s->h;
    unsigned cw = (h * 1080 + 620) / 1240, ch = (w * 1240 + 540) / 1080;
    pan.xres = ((cw > w ? cw : w) + 1) & ~1u;
    pan.yres = ((ch > h ? ch : h) + 1) & ~1u;
    if (pan.xres > panel.mode.xres || pan.yres > panel.mode.yres) return;
    unsigned back = panel.front ^ 1;
    pan.yoffset = back * panel.mode.yres;
    uint16_t *dst = panel.pages + pan.yoffset * panel.pitch;
    if (w != panel.width || h != panel.height) {
        panel.dirty = 3;
        panel.width = w;
        panel.height = h;
        fprintf(stderr, "T113Boy Miyoo64 %ux%u, %d bpp, crop %ux%u\n",
                w,h,s->format->BitsPerPixel,pan.xres,pan.yres);
    }
    if (panel.dirty & (1u << back)) {
        memset(dst, 0, 2*panel.pitch*panel.mode.yres);
        panel.dirty &= ~(1u << back);
    }
    dst += (pan.yres-h)/2*panel.pitch + (pan.xres-w)/2;
    for (unsigned y=0; y<h; y++, dst+=panel.pitch) {
        const uint8_t *src = (const uint8_t *)s->pixels + y*s->pitch;
        if (s->format->BytesPerPixel == 2) {
            memcpy(dst, src, 2*w);
            continue;
        }
        unsigned x=0;
        for (; x+8<=w; x+=8) {
            uint8x8x4_t p = vld4_u8(src+4*x);
            uint16x8_t rgb = vshll_n_u8(p.val[2],8);
            rgb = vsriq_n_u16(rgb,vshll_n_u8(p.val[1],8),5);
            rgb = vsriq_n_u16(rgb,vshll_n_u8(p.val[0],8),11);
            vst1q_u16(dst+x,rgb);
        }
        for (; x<w; x++)
            dst[x] = ((src[4*x+2]&248)<<8) | ((src[4*x+1]&252)<<3) | (src[4*x]>>3);
    }
    if (ioctl(panel.fd,FBIOPAN_DISPLAY,&pan) == 0) panel.front = back;
    else perror("Miyoo64 display");
}

static struct input_pad {
    int fd;
    struct gamepad pad;
    bool onboard;
} devices[24];
static unsigned held;
static Uint32 retry;
static struct port_menu menu;

static void panel_close(void)
{
    if (panel.fd >= 0) {
        ioctl(panel.fd, FBIOPAN_DISPLAY, &panel.mode);
        munmap(panel.pages,4*panel.pitch*panel.mode.yres);
        close(panel.fd);
        panel.fd = -1;
        panel.dirty = 3;
    }
    for (unsigned i=0; i<24; i++) {
        if (devices[i].fd) close(devices[i].fd);
        devices[i].fd = 0;
    }
    retry = held = 0;
    port_menu_poll(&menu);
    if (!menu.child) menu = (struct port_menu){0};
}

static void scan_pads(void)
{
    /* Closing an evdev fd on the T113 can block for 40-100 ms. Discover
     * joydev handlers first, so a hotplug poll never opens the touchscreen,
     * headset jack or controller motion sensors on the rendering thread. */
    FILE *inputs = fopen("/proc/bus/input/devices", "r");
    if (!inputs) return;
    char line[256];
    while (fgets(line, sizeof(line), inputs)) {
        if (strncmp(line, "H: Handlers=", 12) || !strstr(line, "js")) continue;
        char *event = strstr(line, "event");
        unsigned i;
        if (!event || sscanf(event, "event%u", &i) != 1 || i>=24) continue;
        struct input_pad *dev = &devices[i];
        if (dev->fd) continue;
        char path[48], name[128] = {0};
        snprintf(path,sizeof(path),"/dev/input/event%u",i);
        int fd = open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC);
        if (fd<0) continue;
        ioctl(fd,EVIOCGNAME(sizeof(name)-1),name);
        dev->onboard = strstr(name,"PMHID") != NULL;
        if (dev->onboard || pad_probe(fd,&dev->pad)) {
            if (dev->onboard) memset(&dev->pad,0,sizeof(dev->pad));
            dev->fd = fd;
            fprintf(stderr,"T113Boy controller %s\n",name);
        } else close(fd);
    }
    fclose(inputs);
}

static void report_keys(void)
{
    static const SDLKey keys[PAD_MENU] = {
        SDLK_UP,SDLK_DOWN,SDLK_LEFT,SDLK_RIGHT,
        SDLK_SPACE,SDLK_LCTRL,SDLK_LSHIFT,SDLK_LALT,
        SDLK_e,SDLK_t,SDLK_TAB,SDLK_BACKSPACE,SDLK_RETURN,SDLK_RCTRL
    };
    unsigned now = 0;
    for (unsigned i=0; i<24; i++)
        if (devices[i].fd) now |= pad_held(&devices[i].pad);
    now = port_menu_keys(&menu, now);
    for (unsigned j=0; j<PAD_MENU; j++) {
        if (!((held^now) & (1u<<j))) continue;
        SDL_keysym k = {0};
        k.sym = keys[j];
        SDL_PrivateKeyboard(now & (1u<<j) ? SDL_PRESSED : SDL_RELEASED, &k);
    }
    held = now;
}

void t113_pump(void)
{
    Uint32 now = SDL_GetTicks();
    port_menu_poll(&menu);
    bool backlog = false;
    if (!retry || (Sint32)(now-retry)>=0) {
        scan_pads();
        retry = now+1500;
    }
    for (unsigned i=0; i<24; i++) {
        struct input_pad *d = &devices[i];
        if (!d->fd) continue;
        struct input_event e[32];
        ssize_t n = read(d->fd,e,sizeof(e));
        if (n<0 && errno==EINTR) { backlog = true; continue; }
        if (n<0 && errno==EAGAIN) continue;
        if (n<=0) { close(d->fd); d->fd=0; report_keys(); continue; }
        if (n == sizeof(e)) backlog = true;
        for (unsigned j=0; j<n/sizeof(*e); j++) {
            if (d->onboard && e[j].type==EV_KEY) {
                if (e[j].code==BTN_TRIGGER || e[j].code==BTN_SOUTH) e[j].code=BTN_EAST;
                else if (e[j].code==BTN_THUMB || e[j].code==BTN_EAST) e[j].code=BTN_SOUTH;
            }
            pad_event(&d->pad,&e[j]);
            if (e[j].type==EV_SYN) report_keys();
        }
    }
    /* A full batch can be only part of the input queued during SIGSTOP.
     * Keep each pump bounded, and wait for every device to catch up. */
    if (menu.draining && !backlog) {
        report_keys();
        menu.draining = false;
        panel.dirty = 3;
    }
}
