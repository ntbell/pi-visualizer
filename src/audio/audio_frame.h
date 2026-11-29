/* The snapshot of audio features every mode reads once per rendered frame. */
#ifndef VIS_AUDIO_FRAME_H
#define VIS_AUDIO_FRAME_H

#include <stdint.h>

#define VIS_MAX_BANDS 128
#define VIS_WAVE_LEN  512

enum { VIS_GROUP_BASS, VIS_GROUP_MID, VIS_GROUP_TREBLE, VIS_GROUP_COUNT };

typedef struct {
    uint64_t seq;                       /* increments every analysis hop */
    double   time;                      /* seconds of audio analyzed */

    int      num_bands;
    float    bands[VIS_MAX_BANDS];      /* 0..1, log-spaced low→high, AGC'd + smoothed */
    float    band_hz[VIS_MAX_BANDS];    /* center frequency of each band */

    float    group[VIS_GROUP_COUNT];    /* mean level of bass / mid / treble bands, 0..1 */
    float    pulse[VIS_GROUP_COUNT];    /* 1 on an onset in that group, decays to 0 */
    uint32_t onsets[VIS_GROUP_COUNT];   /* onset counters; compare to detect new beats */

    float    centroid;                  /* spectral "brightness", 0 (low) .. 1 (high) */
    float    flux;                      /* overall spectral change this hop, 0..~1 */
    float    level;                     /* overall loudness, 0..1 relative to recent peak */
    int      silent;                    /* below the noise floor: visuals should rest */
    float    rms_db;                    /* input level of the latest hop in dBFS, after gain (for calibration) */

    float    wave[VIS_WAVE_LEN];        /* latest samples, normalized to about -1..1 */
} audio_frame;

#endif
