#include "radio_sleep.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>

static unsigned stops, starts;
static bool on, fail_once;
static GAsyncQueue *started, *release;

static bool suspend_radio(void)
{
    if (!on) return false;
    ++stops;
    if (started) {
        g_async_queue_push(started, &stops);
        assert(g_async_queue_timeout_pop(release, 2000000));
    }
    on = false;
    return true;
}

static bool resume_radio(void)
{
    ++starts;
    if (fail_once) { fail_once = false; return false; }
    on = true;
    return true;
}

int main(void)
{
    struct sleep_radio radio = {.suspend=suspend_radio, .resume=resume_radio};
    radio_request(&radio, true);
    radio_wait(&radio);
    radio_request(&radio, false);
    radio_wait(&radio);
    assert(!on && !stops && !starts);

    on = true;
    radio_request(&radio, true);
    radio_wait(&radio);
    assert(!on && stops == 1);
    fail_once = true;
    radio_request(&radio, false);
    radio_wait(&radio);
    assert(on && starts == 2 && !radio_busy(&radio));

    /* Make the driver slow. Wake must return before we release the block. */
    started = g_async_queue_new();
    release = g_async_queue_new();
    radio_request(&radio, true);
    assert(g_async_queue_timeout_pop(started, 2000000));
    radio_request(&radio, false);
    radio_request(&radio, true);
    radio_request(&radio, false);
    assert(radio_busy(&radio));
    g_async_queue_push(release, &starts);
    radio_wait(&radio);
    assert(on && starts == 3 && stops == 2);
    g_async_queue_unref(started);
    g_async_queue_unref(release);
    return 0;
}
