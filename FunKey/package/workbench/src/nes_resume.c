/* Offline recovery of a paused FCEUmm checkpoint. Never inject controller
 * events into a running application or overwrite the source slot. */
#define _POSIX_C_SOURCE 200809L
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

struct game_info { const char *path; const void *data; size_t size; const char *meta; };
typedef bool (*environment_fn)(unsigned, void *);
typedef void (*video_fn)(const void *, unsigned, unsigned, size_t);
typedef void (*audio_fn)(int16_t, int16_t);
typedef size_t (*batch_fn)(const int16_t *, size_t);
typedef int16_t (*input_fn)(unsigned, unsigned, unsigned, unsigned);

struct core {
    void (*set_environment)(environment_fn);
    void (*set_video_refresh)(video_fn);
    void (*set_audio_sample)(audio_fn);
    void (*set_audio_sample_batch)(batch_fn);
    void (*set_input_poll)(void (*)(void));
    void (*set_input_state)(input_fn);
    void (*init)(void), (*run)(void), (*unload_game)(void), (*deinit)(void);
    bool (*load_game)(const struct game_info *);
    bool (*unserialize)(const void *, size_t), (*serialize)(void *, size_t);
    size_t (*serialize_size)(void);
};

/* Use only the core already selected by the T113Boy FCEUmm package. */
static bool bind_core(void *handle, struct core *api)
{
#define BIND(method) if (!(api->method = dlsym(handle, "retro_" #method))) return false
    BIND(set_environment);
    BIND(set_video_refresh);
    BIND(set_audio_sample);
    BIND(set_audio_sample_batch);
    BIND(set_input_poll);
    BIND(set_input_state);
    BIND(init);
    BIND(run);
    BIND(load_game);
    BIND(unload_game);
    BIND(deinit);
    BIND(serialize);
    BIND(serialize_size);
    BIND(unserialize);
#undef BIND
    return true;
}

static bool start;
static unsigned pixel_bytes = 2;

static bool environment(unsigned cmd, void *data)
{
    switch (cmd) {
    case 3: *(bool *)data = true; return true; /* GET_CAN_DUPE */
    case 9: case 31: *(const char **)data = "/tmp"; return true;
    case 10: /* SET_PIXEL_FORMAT */
        if (*(unsigned *)data > 2) return false;
        pixel_bytes = *(unsigned *)data == 1 ? 4 : 2;
        return true;
    case 17: case 18: *(bool *)data = false; return true;
    case 52: *(unsigned *)data = 0; return true; /* legacy core options */
    default: return false;
    }
}

static void poll_input(void) {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
    return start && !port && device == 1 && !index && id == 3; /* P1 joypad Start */
}

static void discard_sample(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t discard_batch(const int16_t *samples, size_t count) { (void)samples; return count; }

static unsigned char previous[512 * 512 * 4];
static struct { unsigned frames, changes, width, height; bool invalid; } observation;

static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
    if (!data) return;
    if (!w || !h || w > 512 || h > 512 || pitch < w * pixel_bytes ||
        pitch > SIZE_MAX / h || (observation.frames &&
        (observation.width != w || observation.height != h))) {
        observation.invalid = true;
        return;
    }
    observation.width = w;
    observation.height = h;
    size_t row = w * pixel_bytes;
    bool changed = false;
    for (unsigned i = 0; i < h; ++i) {
        const uint8_t *pixels = (const uint8_t *)data + i * pitch;
        uint8_t *last = previous + i * row;
        if (observation.frames && memcmp(last, pixels, row)) changed = true;
        memcpy(last, pixels, row);
    }
    ++observation.frames;
    observation.changes += changed;
}

static int observe(const struct core *api, const void *state, size_t size)
{
    if (!api->unserialize(state, size)) return -1;
    /* Ignore the first few frames after a load while the PPU settles. */
    for (int i = 0; i < 8; ++i) api->run();
    memset(&observation, 0, sizeof observation);
    for (int i = 0; i < 240; ++i) api->run();
    if (observation.invalid || observation.frames < 2) return -1;
    return (int)observation.changes;
}

static bool recover(const struct core *api, const void *state, size_t size, void *candidate)
{
    int before = observe(api, state, size);
    if (before != 0) {
        fputs(before < 0 ? "Cannot verify this checkpoint.\n" :
                           "Checkpoint already shows motion. No change made.\n", stderr);
        return false;
    }
    /* Keep the verification run out of the saved game. A short release
     * interval also handles a checkpoint saved with Start held down. */
    if (!api->unserialize(state, size)) return false;
    for (int i = 0; i < 30; ++i) api->run();
    start = true;
    for (int i = 0; i < 5; ++i) api->run();
    start = false;
    api->run();
    if (!api->serialize(candidate, size)) return false;
    int after = observe(api, candidate, size);
    if (after < 3) {
        fputs("No sustained motion after Start. No copy written.\n", stderr);
        return false;
    }
    printf("Changed frames per 240 samples: %d before, %d after Start.\n", before, after);
    return true;
}

static void *read_regular(const char *path, size_t *size)
{
    struct stat st;
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return NULL;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 16 || st.st_size > 16777216) {
        close(fd);
        return NULL;
    }
    *size = (size_t)st.st_size;
    uint8_t *data = malloc(*size);
    size_t n = 0;
    while (data && n < *size) {
        ssize_t r = read(fd, data + n, *size - n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) { free(data); data = NULL; break; }
        n += (size_t)r;
    }
    close(fd);
    return data;
}

static bool write_new(const char *path, const uint8_t *data, size_t size)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    size_t n = 0;
    while (n < size) {
        ssize_t r = write(fd, data + n, size - n);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) break;
        n += (size_t)r;
    }
    bool ok = n == size && !fsync(fd);
    if (close(fd)) ok = false;
    if (!ok) unlink(path);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 4) {
        fputs("Usage: t113-nes-resume GAME.nes PAUSED.st99 NEW_COPY.stN\n"
              "Use only for a known in-game pause with the matching uncompressed ROM.\n", stderr);
        return 2;
    }
    int result = 1;
    void *handle = NULL, *candidate = NULL;
    struct game_info game = {.path = argv[1]};
    size_t size = 0;
    game.data = read_regular(argv[1], &game.size);
    void *state = read_regular(argv[2], &size);
    if (!game.data || !state || memcmp(game.data, "NES\x1a", 4) || memcmp(state, "FCS", 3)) {
        fputs("Expected an iNES ROM and a matching FCEUmm state.\n", stderr);
        goto done;
    }
    const char *primary = "/mnt/FunKey/.sdlretro/cores/fceumm_libretro.so";
    handle = dlopen(access(primary, R_OK) ? "/mnt/Libretro/cores/fceumm_libretro.so" : primary,
                    RTLD_LOCAL | RTLD_NOW);
    struct core api;
    if (!handle || !bind_core(handle, &api)) {
        fputs("FCEUmm core unavailable.\n", stderr);
        goto done;
    }
    api.set_environment(environment);
    api.set_video_refresh(video);
    api.set_audio_sample(discard_sample);
    api.set_audio_sample_batch(discard_batch);
    api.set_input_poll(poll_input);
    api.set_input_state(input);
    api.init();
    if (api.load_game(&game)) {
        if (size != api.serialize_size() || !(candidate = calloc(1, size)))
            fputs("Unsupported checkpoint size.\n", stderr);
        else if (recover(&api, state, size, candidate)) {
            if (write_new(argv[3], candidate, size)) result = 0;
            else fputs("Cannot create output. Choose a new writable filename.\n", stderr);
        }
        api.unload_game();
    } else fputs("Cannot load ROM.\n", stderr);
    api.deinit();
done:
    if (handle) dlclose(handle);
    free(candidate);
    free(state);
    free((void *)game.data);
    return result;
}
