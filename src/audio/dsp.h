/* Audio analysis: turns a window of mono samples into an audio_frame.
 * Pure computation, no threads or I/O, so it is unit-testable on any machine. */
#ifndef VIS_DSP_H
#define VIS_DSP_H

#include "audio/audio_frame.h"

typedef struct {
    int   sample_rate;      /* Hz */
    int   fft_size;         /* window length, even (power of two recommended) */
    int   hop;              /* samples between analyses */
    int   num_bands;        /* <= VIS_MAX_BANDS */
    float fmin, fmax;       /* band range, Hz */
    float gain_db;          /* input gain applied before analysis */

    float attack_s;         /* band smoothing: rise time constant */
    float release_s;        /* band smoothing: fall time constant */

    float range_db;         /* dynamic range shown, from a band's reference down */
    float agc_decay_db_s;   /* how fast the gain references fall when audio gets quieter */
    float band_agc;         /* 0..1: how much of a quiet band's deficit vs the loudest band is made up */
    float max_boost_db;     /* ...but never more than this */
    float noise_floor_db;   /* RMS below this (dBFS) counts as silence */
    float agc_headroom_db;  /* the loudest-band reference never falls below noise_floor + this,
                               so signals barely above the floor aren't blown up to full scale */

    float onset_k;          /* onset threshold: mean + k * stddev of recent flux */
    float onset_min_flux;   /* ...and at least this much flux */
    float onset_min_level;  /* ...and the group's mean level must reach this (0..1), so faint
                               spill (e.g. a cymbal's attack click in the bass) isn't a beat */
    float onset_refractory_s;
    float pulse_decay_s;

    float bass_max_hz;      /* bands centered below this are "bass" */
    float mid_max_hz;       /* ...below this "mid", above it "treble" */
} dsp_config;

dsp_config dsp_config_default(void);

typedef struct vis_dsp vis_dsp;

vis_dsp *dsp_create(const dsp_config *cfg);
void     dsp_destroy(vis_dsp *d);

/* `window` holds the latest cfg->fft_size samples, newest last. Call once per hop. */
void     dsp_process(vis_dsp *d, const float *window, audio_frame *out);

#endif
