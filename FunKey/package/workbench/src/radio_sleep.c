#include "radio_sleep.h"

static GMutex lock;
static GCond finished;

static gpointer transition(gpointer arg)
{
    struct sleep_radio *r = arg;
    g_mutex_lock(&lock);
    for (;;) {
        bool sleep = r->sleeping;
        g_mutex_unlock(&lock);
        if (sleep && !r->restore)
            r->restore = r->suspend();
        else if (!sleep && r->restore) {
            for (int i = 0; i < 3; ++i) {
                if (r->resume()) { r->restore = false; break; }
                g_usleep(100000);
            }
            if (r->restore) {
                /* Do not let a stale snapshot override later Settings changes. */
                g_warning("Could not restore wireless power after sleep");
                r->restore = false;
            }
        }
        g_mutex_lock(&lock);
        /* A tap can arrive while a driver is still switching off. */
        if (r->sleeping == sleep) break;
    }
    r->busy = false;
    g_cond_broadcast(&finished);
    g_mutex_unlock(&lock);
    return NULL;
}

void radio_request(struct sleep_radio *r, bool sleeping)
{
    g_mutex_lock(&lock);
    r->sleeping = sleeping;
    if (!r->busy && (sleeping || r->restore)) {
        r->busy = true;
        g_thread_unref(g_thread_new("sleep-radio", transition, r));
    }
    g_mutex_unlock(&lock);
}

bool radio_busy(struct sleep_radio *r)
{
    g_mutex_lock(&lock);
    bool busy = r->busy;
    g_mutex_unlock(&lock);
    return busy;
}

void radio_wait(struct sleep_radio *r)
{
    g_mutex_lock(&lock);
    while (r->busy) g_cond_wait(&finished, &lock);
    g_mutex_unlock(&lock);
}
