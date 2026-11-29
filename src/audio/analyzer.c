#include "audio/analyzer.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

static void *analyzer_main(void *arg)
{
    vis_analyzer *a = arg;
    const int n = a->cfg.fft_size, hop = a->cfg.hop;
    audio_frame frame;
    memset(&frame, 0, sizeof frame);

    /* Sleep about half a hop between checks: ~190 cheap wakeups per second. */
    long nap_ns = (long)(0.5e9 * hop / a->cfg.sample_rate);
    struct timespec nap = { 0, nap_ns };

    while (atomic_load(&a->running)) {
        pthread_mutex_lock(&a->lock);
        if (a->has_pending) {
            vis_dsp *nd = dsp_create(&a->pending);
            if (nd) {
                dsp_destroy(a->dsp);
                a->dsp = nd;
                a->cfg = a->pending;
            }
            a->has_pending = 0;
        }
        pthread_mutex_unlock(&a->lock);

        while (ring_available(a->ring) >= (size_t)hop) {
            memmove(a->window, a->window + hop, sizeof(float) * (n - hop));
            ring_read(a->ring, a->window + (n - hop), hop);
            dsp_process(a->dsp, a->window, &frame);
            pthread_mutex_lock(&a->lock);
            a->latest = frame;
            pthread_mutex_unlock(&a->lock);
        }
        nanosleep(&nap, NULL);
    }
    return NULL;
}

int analyzer_start(vis_analyzer *a, vis_ring *ring, const dsp_config *cfg)
{
    memset(a, 0, sizeof *a);
    a->ring = ring;
    a->cfg = *cfg;
    a->dsp = dsp_create(cfg);
    a->window = calloc(cfg->fft_size, sizeof(float));
    if (!a->dsp || !a->window) {
        dsp_destroy(a->dsp);
        free(a->window);
        return -1;
    }
    pthread_mutex_init(&a->lock, NULL);
    atomic_store(&a->running, 1);
    if (pthread_create(&a->thread, NULL, analyzer_main, a) != 0) {
        atomic_store(&a->running, 0);
        dsp_destroy(a->dsp);
        free(a->window);
        return -1;
    }
    return 0;
}

void analyzer_latest(vis_analyzer *a, audio_frame *out)
{
    pthread_mutex_lock(&a->lock);
    *out = a->latest;
    pthread_mutex_unlock(&a->lock);
}

void analyzer_reconfigure(vis_analyzer *a, const dsp_config *cfg)
{
    if (cfg->fft_size != a->cfg.fft_size || cfg->hop != a->cfg.hop)
        return;
    pthread_mutex_lock(&a->lock);
    a->pending = *cfg;
    a->has_pending = 1;
    pthread_mutex_unlock(&a->lock);
}

void analyzer_stop(vis_analyzer *a)
{
    if (!atomic_load(&a->running))
        return;
    atomic_store(&a->running, 0);
    pthread_join(a->thread, NULL);
    pthread_mutex_destroy(&a->lock);
    dsp_destroy(a->dsp);
    free(a->window);
}
