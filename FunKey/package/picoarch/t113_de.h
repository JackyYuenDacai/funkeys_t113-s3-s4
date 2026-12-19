#ifndef T113_DE_H
#define T113_DE_H

#include <fcntl.h>
#include <sys/mman.h>
#include <time.h>
#include "t113_crop.h"
#include "t113_geometry.h"

/* The SDL shadow surface remains available for menus and software filters.
 * Only the DE backend writes to these two framebuffer pages. */
static struct {
    int fd;
    uint8_t *map;
    struct fb_var_screeninfo mode;
    struct t113_view view;
    unsigned width, height, front, back;
    unsigned dirty;
    bool active, verify, stats;
    uint64_t next, last, copy_us;
    unsigned frames, flips;
} de = { .fd = -1 };

#define T113_PAGE_BYTES ((size_t)SCREEN_PITCH * SCREEN_HEIGHT)
#define T113_REFRESH_US 16925

static uint64_t de_time(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

static bool de_page_layout(int fd, struct fb_var_screeninfo *v)
{
    struct fb_fix_screeninfo fix;
    return !ioctl(fd, FBIOGET_VSCREENINFO, v) &&
        !ioctl(fd, FBIOGET_FSCREENINFO, &fix) &&
        v->xres == SCREEN_WIDTH && v->yres == SCREEN_HEIGHT &&
        !v->xoffset && v->xres_virtual == SCREEN_WIDTH &&
        v->yres_virtual >= 2 * SCREEN_HEIGHT && fix.ypanstep &&
        !(SCREEN_HEIGHT % fix.ypanstep) && fix.line_length == SCREEN_PITCH &&
        fix.smem_len >= 2 * T113_PAGE_BYTES && v->bits_per_pixel == 16 &&
        v->red.offset == 11 && v->green.offset == 5 && !v->blue.offset &&
        v->red.length == 5 && v->green.length == 6 && v->blue.length == 5;
}

/* fbcon's software blits always target page zero. Startup can inherit
 * page one from another game. Preserve its splash before switching pages,
 * even when the scaler or in-game page flipping has been disabled. */
static void de_prepare_fbcon(void)
{
    const char *device = getenv("SDL_FBDEV");
    if ((device && strcmp(device, "/dev/fb0")) || access("/dev/disp", F_OK))
        return;
    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0) return;
    struct fb_var_screeninfo v;
    if (de_page_layout(fd, &v) && v.yoffset == SCREEN_HEIGHT) {
        uint8_t *map = mmap(NULL, 2 * T113_PAGE_BYTES, PROT_READ | PROT_WRITE,
                            MAP_SHARED, fd, 0);
        if (map != MAP_FAILED) {
            memcpy(map, map + T113_PAGE_BYTES, T113_PAGE_BYTES);
            munmap(map, 2 * T113_PAGE_BYTES);
        }
        v.yoffset = 0;
        if (ioctl(fd, FBIOPAN_DISPLAY, &v) < 0)
            PA_WARN("Could not select framebuffer page zero for SDL\n");
    }
    close(fd);
}

/* Only the ioctl runs off-thread. Never reuse the old front page until
 * the driver has finished its vblank wait. There is at most one job. */
static struct {
    SDL_Thread *thread;
    SDL_sem *submit, *done;
    struct fb_var_screeninfo pan;
    bool pending, stop;
    int result;
    uint64_t completed;
} flip;

static int de_worker(void *unused)
{
    for (;;) {
        SDL_SemWait(flip.submit);
        if (flip.stop) return 0;
        flip.result = ioctl(de.fd, FBIOPAN_DISPLAY, &flip.pan);
        flip.completed = de_time();
        SDL_SemPost(flip.done);
    }
}

static bool de_wait(void)
{
    if (!flip.pending) return true;
    SDL_SemWait(flip.done);
    flip.pending = false;
    if (flip.result < 0) return false;
    de.front = de.back;
    de.last = flip.completed;
    if (de.stats) de.flips++;
    return true;
}

static void de_stop_worker(void)
{
    if (flip.thread) {
        de_wait();
        flip.stop = true;
        SDL_SemPost(flip.submit);
        SDL_WaitThread(flip.thread, NULL);
    }
    if (flip.submit) SDL_DestroySemaphore(flip.submit);
    if (flip.done) SDL_DestroySemaphore(flip.done);
    memset(&flip, 0, sizeof(flip));
}

static bool de_open(void)
{
    if (getenv("PICOARCH_NO_DE") || access("/dev/disp", F_OK))
        return false;
    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    struct fb_var_screeninfo v, actual;
    if (!de_page_layout(fd, &v) || v.yoffset ||
        !t113_read_crop(&v, &actual) || actual.xres != v.xres || actual.yres != v.yres)
        goto fail;

    void *map = mmap(NULL, 2 * T113_PAGE_BYTES, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) goto fail;
    de.map = map;
    de.mode = v;
    de.fd = fd;
    de.stats = getenv("PICOARCH_STATS") != NULL;
    if (!strcmp(core_name, "pcsx_rearmed") && !getenv("PICOARCH_SYNC_PAN")) {
        flip.submit = SDL_CreateSemaphore(0);
        flip.done = SDL_CreateSemaphore(0);
        if (flip.submit && flip.done)
            flip.thread = SDL_CreateThread(de_worker, NULL);
        if (!flip.thread) de_stop_worker();
    }
    return true;
fail:
    close(fd);
    return false;
}

static void de_fullscreen(void)
{
    if (!de.active) return;
    de_wait();
    if (ioctl(de.fd, FBIOPAN_DISPLAY, &de.mode) < 0)
        PA_WARN("Could not restore the full framebuffer crop\n");
    de.active = false;
    de.front = 0;
    de.next = de.last = 0;
    need_full_clear = 1;
}

static void de_close(void)
{
    if (de.fd < 0) return;
    de_fullscreen();
    de_stop_worker();
    munmap(de.map, 2 * T113_PAGE_BYTES);
    close(de.fd);
    de.fd = -1;
}

static uint8_t *de_pixels(void)
{
    return de.map + de.back * T113_PAGE_BYTES +
        de.view.y * SCREEN_PITCH + de.view.x * SCREEN_BPP;
}

/* Recreate a full-size SDL image only on screenshot, save or menu entry. */
static void de_snapshot(void)
{
    if (!de.active) return;
    need_full_clear = 1;
    scale(de.width, de.height, SCREEN_PITCH, de_pixels(), screen->pixels);
}

static bool de_draw(const void *data, unsigned w, unsigned h, size_t pitch)
{
    if (de.fd < 0 || !use_display_engine || rotate_display ||
        (scale_size != SCALE_SIZE_SCALED && scale_size != SCALE_SIZE_STRETCHED) ||
        !data || w > SCREEN_WIDTH || h > SCREEN_HEIGHT ||
        pitch < w * SCREEN_BPP || pitch > SIZE_MAX / SCREEN_HEIGHT)
        return false;

    unsigned ax = w, ay = h;
    /* Match PicoArch's pixel aspect corrections for non-square pixels. */
    if (scale_size == SCALE_SIZE_STRETCHED) {
        ax = SCREEN_WIDTH; ay = SCREEN_HEIGHT;
    } else if (w == 384 && h == 224) {
        ax = 10; ay = 7;
    } else if (strstr(core_name, "pcsx")) {
        ax = 4; ay = 3;
    } else if (strstr(core_name, "snes")) {
        ax = 8; ay = 7;
    }
    struct t113_view v;
    if (!t113_viewport(w, h, ax, ay, &v)) return false;
    if (!de_wait()) {
        PA_WARN("T113 DE pan failed, using software scaling\n");
        de_close();
        return false;
    }
    if (!de.active || w != de.width || h != de.height ||
        v.w != de.view.w || v.h != de.view.h) {
        de.active = true;
        de.verify = true;
        de.dirty = 3;
        de.view = v;
        de.width = w;
        de.height = h;
    }
    de.back = de.front ^ 1;
    uint64_t start = de.stats ? de_time() : 0;
    if (de.dirty & (1u << de.back)) {
        memset(de.map + de.back * T113_PAGE_BYTES, 0, T113_PAGE_BYTES);
        de.dirty &= ~(1u << de.back);
    }
    uint8_t *dst = de_pixels();
    for (unsigned y = 0; y < h; y++)
        memcpy(dst + y * SCREEN_PITCH, (const uint8_t *)data + y * pitch, w * SCREEN_BPP);
    if (de.stats) de.copy_us += de_time() - start;
    return true;
}

/* A pan blocks until vblank. Keep the emulation clock independent for
 * 50/60 Hz cores, presenting at most one image per LCD refresh. */
static bool de_due(void)
{
    uint64_t now = de_time();
    if (!limit_frames) {
        de.next = 0;
        return now - de.last >= T113_REFRESH_US;
    }
    if (flip.thread) {
        if (!de.next || now > de.next + 50000 || de.next > now + 50000)
            de.next = now;
        if (de.next > now) usleep(de.next - now);
        de.next += frame_time;
        /* Keep the audio clock running when the panel falls behind.
         * Skip a submission only if the last pan just completed. */
        return now <= de.next || now >= de.last + T113_REFRESH_US / 2;
    }
    if (frame_rate >= 59.0 && frame_rate <= 59.2) return true;
    if (!de.next || now > de.next + 100000 || de.next > now + 100000)
        de.next = now;
    de.next += frame_time;
    if (de.last && de.next < de.last + T113_REFRESH_US / 2)
        return false;
    if (de.next > now + T113_REFRESH_US / 2)
        usleep(de.next - now - T113_REFRESH_US / 2);
    return true;
}

static bool de_present(void)
{
    if (de.stats && ++de.frames == 180) {
        fprintf(stderr, "DE %u frames, %u pans, %llu us/copy\n",
                de.frames, de.flips, (unsigned long long)(de.copy_us / de.frames));
        de.frames = de.flips = de.copy_us = 0;
    }
    if (!de.verify && !de_due()) return true;
    struct fb_var_screeninfo pan = de.mode;
    pan.xres = de.view.w;
    pan.yres = de.view.h;
    pan.yoffset = de.back * SCREEN_HEIGHT;
    if (flip.thread && !de.verify) {
        flip.pan = pan;
        flip.pending = true;
        SDL_SemPost(flip.submit);
        return true;
    }
    if (ioctl(de.fd, FBIOPAN_DISPLAY, &pan) < 0) return false;
    de.front = de.back;
    de.last = de_time();
    if (de.stats) de.flips++;
    if (de.verify) {
        struct fb_var_screeninfo actual, mode = de.mode;
        mode.yoffset = pan.yoffset;
        if (!t113_read_crop(&mode, &actual) ||
            actual.xres != pan.xres || actual.yres != pan.yres)
            return false;
        de.verify = false;
        PA_INFO("T113 DE: %ux%u input, %ux%u crop, %ux%u output\n",
                de.width, de.height, pan.xres, pan.yres, de.mode.xres, de.mode.yres);
    }
    return true;
}
#endif
