#include "controls.h"
#include <alsa/asoundlib.h>
#include <math.h>
#include <pthread.h>

/* One pending cue, so a held D-pad never builds a backlog. Release the
 * codec after playback and join the worker before handing off to SDL. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake = PTHREAD_COND_INITIALIZER;
static pthread_t thread;
static int pending, gain;
static bool running, stopping;

static void play(int tone, int level)
{
    int16_t samples[2 * 5760];
    int frames = tone == CHIME ? 5760 : tone == POP ? 2880 : 1680;
    for (int i = 0; i < frames; i++) {
        double t = i / 48000.0;
        double freq = tone == TICK ? 1120 : tone == POP ? 820 - 4400*t :
                      i < 2400 ? 660 : 990;
        int pos = tone == CHIME && i >= 2400 ? i-2400 : i;
        int end = tone == CHIME && i < 2400 ? 2400 : frames;
        double env = fmin(1, pos/96.0) * fmin(1, (end-i)/300.0) * exp(-pos/1300.0);
        samples[2*i] = samples[2*i+1] = 3000*level * env * sin(6.28318530718 * freq * t);
    }
    snd_pcm_t *pcm;
    int rc = snd_pcm_open(&pcm, "default", SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK);
    if (rc >= 0) {
        snd_pcm_nonblock(pcm, 0);
        rc = snd_pcm_set_params(pcm, SND_PCM_FORMAT_S16_LE, SND_PCM_ACCESS_RW_INTERLEAVED,
                                2, 48000, 1, 85000);
        for (int i = 0; rc >= 0 && i < frames;) {
            rc = snd_pcm_writei(pcm, samples+2*i, frames-i);
            if (rc <= 0) break;
            i += rc;
        }
        if (rc >= 0) rc = snd_pcm_drain(pcm);
        snd_pcm_close(pcm);
    }
    if (rc < 0) fprintf(stderr, "T113Boy sound: %s\n", snd_strerror(rc));
}

static void *worker(void *unused)
{
    (void)unused;
    pthread_mutex_lock(&lock);
    for (;;) {
        while (!pending && !stopping) pthread_cond_wait(&wake, &lock);
        if (!pending) break;
        int cue = pending, level = gain;
        pending = 0;
        pthread_mutex_unlock(&lock);
        play(cue, level);
        pthread_mutex_lock(&lock);
    }
    pthread_mutex_unlock(&lock);
    return NULL;
}

void sound_play(int tone, int level)
{
    if (tone <= SILENT || tone >= TONES || level < 1 || level > 5) return;
    pthread_mutex_lock(&lock);
    if (!running) running = !pthread_create(&thread, NULL, worker, NULL);
    if (running) {
        pending = tone;
        gain = level;
        pthread_cond_signal(&wake);
    }
    pthread_mutex_unlock(&lock);
}

void sound_stop(void)
{
    if (!running) return;
    pthread_mutex_lock(&lock);
    stopping = true;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
    pthread_join(thread, NULL);
    stopping = running = false;
}
