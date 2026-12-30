/* Linux host test against the patched PicoArch build directory ($src).
 * cc -std=gnu11 -DFUNKEY_S -I"$src" -I"$src/libretro-common/include" \
 *    $(sdl-config --cflags) -ffunction-sections -fdata-sections \
 *    tests/audio.c -Wl,--gc-sections -o /tmp/pico-audio-test
 * All SDL calls are stubs. No device or graphical session is required. */
#undef NDEBUG
#include <assert.h>
#include "plat_funkey.c"

unsigned current_audio_buffer_size = 5;
double frame_rate, sample_rate;
int enable_audio, enable_drc, limit_frames = 1;
bool should_quit;
int g_menuscreen_w, g_menuscreen_h, g_menuscreen_pp;
int g_menubg_src_w, g_menubg_src_h, g_menubg_src_pp;
void *g_menuscreen_ptr;
static int opens, closes, waits, fail, drain_after;
static bool opened, locked;
static SDL_AudioSpec device;

void pa_log(enum retro_log_level l, const char *fmt, ...) { (void)l; (void)fmt; }
void scale_update_scaler(void) {}
void in_probe(void) {}
int in_sdl_init(const struct in_pdata *pd, void (*cb)(void *))
{
    assert(pd && cb);
    return 0;
}
int SDL_Init(Uint32 flags) { assert(flags == SDL_INIT_VIDEO); return 0; }
char *SDL_VideoDriverName(char *buf, int size) { (void)buf; (void)size; return NULL; }
SDL_Surface *SDL_SetVideoMode(int w, int h, int bits, Uint32 flags)
{
    static SDL_Surface surface;
    assert(w && h && bits && flags == SDL_SWSURFACE);
    return &surface;
}
int SDL_ShowCursor(int toggle) { return toggle; }
char *SDL_GetError(void) { return "simulated device failure"; }
int SDL_InitSubSystem(Uint32 flags)
{
    assert(flags == SDL_INIT_AUDIO && !opened);
    return fail == 1 ? -1 : 0;
}
void SDL_QuitSubSystem(Uint32 flags) { assert(flags == SDL_INIT_AUDIO && !opened); }
int SDL_OpenAudio(SDL_AudioSpec *request, SDL_AudioSpec *got)
{
    assert(!opened && request->freq > 0 && request->channels == 2 && request->callback);
    if (fail == 2) return -1;
    *got = device = *request;
    opened = true;
    ++opens;
    return 0;
}
void SDL_CloseAudio(void) { assert(opened && !locked); opened = false; ++closes; }
void SDL_PauseAudio(int pause) { assert(opened && !locked); (void)pause; }
void SDL_LockAudio(void) { assert(opened && !locked); locked = true; }
void SDL_UnlockAudio(void) { assert(locked); locked = false; }
void plat_sleep_ms(int ms)
{
    assert(!locked && ms == 1 && ++waits <= 32);
    if (drain_after && waits == drain_after) {
        struct audio_frame output[4];
        device.callback(NULL, (Uint8 *)output, sizeof(output));
    }
}

int main(void)
{
    struct audio_frame input[] = {{12, -20}, {21, 30}};
    unsetenv("PICOARCH_NO_AUDIO");
    assert(!plat_init() && !opens);
    enable_audio = 1;
    assert(!plat_reinit() && !opens); /* load_config before core_load_content */
    plat_sound_write(input, 1);
    frame_rate = 59.73;
    sample_rate = 32768;
    enable_audio = 0;
    assert(!plat_reinit() && !opens);
    enable_audio = 1;
    setenv("PICOARCH_NO_AUDIO", "1", 1);
    assert(!plat_reinit() && !opens);
    unsetenv("PICOARCH_NO_AUDIO");
    for (fail = 1; fail <= 2; ++fail) {
        assert(!plat_reinit() && !opened && plat_sound_occupancy() < 0);
        plat_sound_write(input, 2);
        plat_sound_resize_buffer();
        assert(!audio.buf && !waits && !closes);
    }

    fail = 0;
    assert(!plat_reinit() && opens == 1 && device.freq == 32768);
    assert(!plat_reinit() && opens == 1 && closes == 0);
    plat_sound_write(input, 2);
    struct audio_frame output[4];
    memset(output, 0x33, sizeof(output));
    device.callback(NULL, (Uint8 *)output, sizeof(output));
    assert(!memcmp(input, output, sizeof(input)));
    assert(!output[2].left && !output[2].right && !output[3].left && !output[3].right);

    /* A blocked ALSA writer must not hold up every subsequent sample. */
    audio.buf_w = audio.max_buf_w;
    plat_sound_write(input, 2);
    assert(!locked && waits == 32 && plat_sound_occupancy() < 0);
    for (int i = 0; i < 1024; ++i) plat_sound_write(input, 1);
    assert(!locked && waits == 32);
    device.callback(NULL, (Uint8 *)output, sizeof(output));
    plat_sound_write(input, 1);
    assert(!locked && plat_sound_occupancy() > 0);

    /* Fast-forward bypasses waits, a normal short backpressure still drains. */
    audio.buf_w = audio.max_buf_w;
    limit_frames = 0;
    waits = 0;
    plat_sound_write(input, 2);
    assert(!locked && !waits);
    limit_frames = 1;
    drain_after = 3;
    plat_sound_write(input, 2);
    assert(!locked && waits == 3 && plat_sound_occupancy() > 0);

    /* Reconfigure a fractional-rate core, then one above the output rate limit. */
    enable_drc = 1;
    sample_rate = 44100.5;
    assert(!plat_reinit() && opens == 2 && closes == 1);
    assert(!plat_reinit() && opens == 2 && closes == 1);
    sample_rate = 65536;
    assert(!plat_reinit() && opens == 3 && closes == 2 && device.freq == 48000);
    plat_sound_write(input, 2);
    assert(!locked && audio.buf_w > 0);
    enable_audio = 0;
    assert(!plat_reinit() && !opened && !audio.buf && !audio.buf_len);
    plat_sound_write(input, 2);
    enable_audio = 1;
    assert(!plat_reinit() && opened);
    plat_sound_finish();
    plat_sound_finish();
    assert(!opened && !locked && opens == closes);
    puts("PicoArch audio lifecycle and backpressure tests passed");
    return 0;
}
