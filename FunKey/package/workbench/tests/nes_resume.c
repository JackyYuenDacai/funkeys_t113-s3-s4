#undef NDEBUG
#define main nes_resume_main
#include "../src/nes_resume.c"
#undef main
#include <assert.h>

struct sample { bool paused; unsigned tick; };
static struct sample game;
static bool refuse, reject, mute;
static unsigned taps;

static bool restore(const void *data, size_t size)
{
    assert(size == sizeof(game));
    memcpy(&game, data, size);
    return !reject;
}

static bool save(void *data, size_t size)
{
    assert(!start && size == sizeof(game));
    memcpy(data, &game, size);
    return true;
}

static void frame(void)
{
    assert(!input(1, 1, 0, 3) && !input(0, 1, 0, 2));
    if (input(0, 1, 0, 3)) {
        ++taps;
        if (!refuse) game.paused = false;
    }
    if (!game.paused) ++game.tick;
    /* Different padding bytes must not count as new pixels. */
    static uint16_t line[2];
    line[0] = game.tick;
    ++line[1];
    if (!mute) video(line, 1, 1, sizeof line);
}

int main(void)
{
    struct core mock = {.unserialize=restore, .serialize=save, .run=frame};
    struct sample source = {.paused=true, .tick=42}, candidate = {0};
    assert(recover(&mock, &source, sizeof source, &candidate));
    assert(taps == 5 && !start && source.paused && source.tick == 42);
    assert(!candidate.paused && candidate.tick == 48); /* Excludes verification frames. */
    taps = 0;
    assert(!recover(&mock, &candidate, sizeof source, &game) && !taps);
    refuse = true;
    assert(!recover(&mock, &source, sizeof source, &candidate));
    reject = true;
    assert(!recover(&mock, &source, sizeof source, &candidate));
    reject = false;
    mute = true;
    assert(!recover(&mock, &source, sizeof source, &candidate));

    char dir[] = "/tmp/nes-resume-XXXXXX", path[128];
    assert(mkdtemp(dir));
    snprintf(path, sizeof path, "%s/copy", dir);
    const uint8_t data[20] = {1,2,3}, other[20] = {4,5,6};
    assert(write_new(path, data, sizeof data));
    assert(!write_new(path, other, sizeof other));
    size_t size = 0;
    void *readback = read_regular(path, &size);
    assert(readback && size == sizeof data && !memcmp(data, readback, sizeof data));
    free(readback);
    assert(!unlink(path) && !rmdir(dir));
    return 0;
}
