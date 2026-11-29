/* Analysis thread: pulls samples from the ring, runs the DSP once per hop and
 * publishes the newest audio_frame for the renderer. */
#ifndef VIS_ANALYZER_H
#define VIS_ANALYZER_H

#include <pthread.h>
#include <stdatomic.h>

#include "audio/dsp.h"
#include "audio/ring.h"

typedef struct {
    vis_ring *ring;
    vis_dsp *dsp;
    dsp_config cfg;
    float *window;
    pthread_t thread;
    atomic_int running;
    pthread_mutex_t lock;       /* guards `latest` and `pending`; held only briefly */
    audio_frame latest;
    dsp_config pending;
    int has_pending;
} vis_analyzer;

int  analyzer_start(vis_analyzer *a, vis_ring *ring, const dsp_config *cfg);
void analyzer_latest(vis_analyzer *a, audio_frame *out);
/* Swap in new analysis settings (applied by the analysis thread). Invalid
 * settings are ignored. fft_size and hop must stay the same. */
void analyzer_reconfigure(vis_analyzer *a, const dsp_config *cfg);
void analyzer_stop(vis_analyzer *a);

#endif
