/* DSP tests with synthetic signals. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "audio/dsp.h"
#include "test.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

typedef float (*signal_fn)(long i, void *ctx);

/* Feed `seconds` of signal through the DSP hop by hop; `cb` sees every frame. */
typedef void (*frame_cb)(const audio_frame *f, void *ctx);

static void run(vis_dsp *d, const dsp_config *c, signal_fn sig, void *sctx,
                double seconds, long *pos, float *window, frame_cb cb, void *cctx)
{
    static audio_frame f;
    long hops = (long)(seconds * c->sample_rate / c->hop);
    for (long h = 0; h < hops; h++) {
        memmove(window, window + c->hop, sizeof(float) * (c->fft_size - c->hop));
        for (int i = 0; i < c->hop; i++)
            window[c->fft_size - c->hop + i] = sig((*pos)++, sctx);
        dsp_process(d, window, &f);
        if (cb) cb(&f, cctx);
    }
    if (!cb) return;
}

/* --- signals --- */

typedef struct { float hz, amp; } sine_ctx;
static float sig_sine(long i, void *ctx)
{
    sine_ctx *s = ctx;
    return s->amp * sinf(2.0f * (float)M_PI * s->hz * i / 48000.0f);
}

static float sig_silence(long i, void *ctx) { (void)i; (void)ctx; return 0.0f; }

static unsigned rng_state = 12345;
static float noise(void)
{
    rng_state = rng_state * 1664525u + 1013904223u;
    return ((rng_state >> 8) / 8388608.0f) - 1.0f;   /* -1..1 */
}

/* Kick drum: decaying 55 Hz sine every `period` seconds over quiet noise. */
typedef struct { float period; } kick_ctx;
static float sig_kicks(long i, void *ctx)
{
    kick_ctx *k = ctx;
    double t = i / 48000.0;
    double tk = fmod(t, k->period);
    float kick = (float)(0.8 * exp(-tk * 18.0) * sin(2 * M_PI * 55.0 * tk));
    return kick + 0.003f * noise();
}

/* Hi-hat: short bursts of high-passed noise. A second difference (12 dB/octave)
 * puts the bass content ~75 dB below the treble, like a real cymbal; a gentler
 * first difference leaves audible energy around 200 Hz that legitimately
 * triggers bass onsets. */
typedef struct { float period; float prev1, prev2; } hat_ctx;
static float sig_hats(long i, void *ctx)
{
    hat_ctx *h = ctx;
    double t = i / 48000.0;
    double th = fmod(t, h->period);
    float n = noise();
    float hp = n - 2.0f * h->prev1 + h->prev2;
    h->prev2 = h->prev1;
    h->prev1 = n;
    float env = (float)exp(-th * 60.0);
    return 0.2f * env * hp + 0.003f * noise();
}

/* --- frame collectors --- */

typedef struct { audio_frame last; } last_ctx;
static void keep_last(const audio_frame *f, void *ctx) { ((last_ctx *)ctx)->last = *f; }

static int argmax(const float *v, int n)
{
    int best = 0;
    for (int i = 1; i < n; i++)
        if (v[i] > v[best]) best = i;
    return best;
}

/* --- tests --- */

static void test_sine_lands_in_right_band(void)
{
    dsp_config c = dsp_config_default();
    float freqs[] = { 60, 150, 440, 1000, 3000, 8000, 12000 };
    int prev_band = -1;
    for (size_t k = 0; k < sizeof freqs / sizeof *freqs; k++) {
        vis_dsp *d = dsp_create(&c);
        float *w = calloc(c.fft_size, sizeof(float));
        long pos = 0;
        sine_ctx s = { freqs[k], 0.5f };
        last_ctx lc;
        run(d, &c, sig_sine, &s, 1.0, &pos, w, keep_last, &lc);

        int b = argmax(lc.last.bands, lc.last.num_bands);
        float center = lc.last.band_hz[b];
        float octaves_off = fabsf(log2f(center / freqs[k]));
        CHECK(octaves_off < 0.25f, "%.0f Hz peaked in band %d (%.0f Hz)", freqs[k], b, center);
        CHECK(b > prev_band, "%.0f Hz band %d should be above previous %d", freqs[k], b, prev_band);
        CHECK(lc.last.bands[b] > 0.9f, "%.0f Hz peak level %.2f", freqs[k], lc.last.bands[b]);

        /* Bands far from the tone should be much lower. */
        int far = b > lc.last.num_bands / 2 ? 0 : lc.last.num_bands - 1;
        CHECK(lc.last.bands[far] < 0.35f, "%.0f Hz: far band %d level %.2f", freqs[k], far, lc.last.bands[far]);
        prev_band = b;
        free(w);
        dsp_destroy(d);
    }
}

static void test_groups_and_centroid(void)
{
    dsp_config c = dsp_config_default();
    float centroid[2], bass[2], treble[2];
    float hz[2] = { 80, 6000 };
    for (int k = 0; k < 2; k++) {
        vis_dsp *d = dsp_create(&c);
        float *w = calloc(c.fft_size, sizeof(float));
        long pos = 0;
        sine_ctx s = { hz[k], 0.5f };
        last_ctx lc;
        run(d, &c, sig_sine, &s, 1.5, &pos, w, keep_last, &lc);
        centroid[k] = lc.last.centroid;
        bass[k] = lc.last.group[VIS_GROUP_BASS];
        treble[k] = lc.last.group[VIS_GROUP_TREBLE];
        free(w);
        dsp_destroy(d);
    }
    CHECK(centroid[0] < 0.35f && centroid[1] > 0.6f, "centroid low=%.2f high=%.2f", centroid[0], centroid[1]);
    CHECK(bass[0] > treble[0], "80 Hz: bass %.2f > treble %.2f", bass[0], treble[0]);
    CHECK(treble[1] > bass[1], "6 kHz: treble %.2f > bass %.2f", treble[1], bass[1]);
}

static void test_silence(void)
{
    dsp_config c = dsp_config_default();
    vis_dsp *d = dsp_create(&c);
    float *w = calloc(c.fft_size, sizeof(float));
    long pos = 0;
    last_ctx lc;
    run(d, &c, sig_silence, NULL, 0.5, &pos, w, keep_last, &lc);
    CHECK(lc.last.silent, "silence flagged");
    float mx = 0;
    int finite = 1;
    for (int b = 0; b < lc.last.num_bands; b++) {
        if (lc.last.bands[b] > mx) mx = lc.last.bands[b];
        if (!isfinite(lc.last.bands[b])) finite = 0;
    }
    for (int i = 0; i < VIS_WAVE_LEN; i++)
        if (!isfinite(lc.last.wave[i])) finite = 0;
    CHECK(finite, "no NaN/inf in silence");
    CHECK(mx < 0.01f, "bands at rest in silence (max %.3f)", mx);
    CHECK(lc.last.onsets[0] + lc.last.onsets[1] + lc.last.onsets[2] == 0, "no onsets in silence");

    /* Tone then silence: bands fall back to rest. */
    sine_ctx s = { 1000, 0.5f };
    run(d, &c, sig_sine, &s, 0.5, &pos, w, NULL, NULL);
    run(d, &c, sig_silence, NULL, 1.0, &pos, w, keep_last, &lc);
    mx = lc.last.bands[argmax(lc.last.bands, lc.last.num_bands)];
    CHECK(mx < 0.05f, "bands decay after tone stops (max %.3f)", mx);
    free(w);
    dsp_destroy(d);
}

static void test_agc_quiet_and_loud(void)
{
    dsp_config c = dsp_config_default();
    float amps[] = { 0.7f, 0.003f };   /* about -3 dBFS and -50 dBFS */
    float peak[2];
    for (int k = 0; k < 2; k++) {
        vis_dsp *d = dsp_create(&c);
        float *w = calloc(c.fft_size, sizeof(float));
        long pos = 0;
        sine_ctx s = { 500, amps[k] };
        last_ctx lc;
        run(d, &c, sig_sine, &s, 2.0, &pos, w, keep_last, &lc);
        peak[k] = lc.last.bands[argmax(lc.last.bands, lc.last.num_bands)];
        CHECK(!lc.last.silent, "amp %.3f not silent", amps[k]);
        float expect = 20.0f * log10f(amps[k] / sqrtf(2.0f));
        CHECK(fabsf(lc.last.rms_db - expect) < 1.0f, "rms_db %.1f vs expected %.1f dBFS", lc.last.rms_db, expect);
        free(w);
        dsp_destroy(d);
    }
    CHECK(fabsf(peak[0] - peak[1]) < 0.1f, "loud %.2f vs quiet %.2f fill the display alike", peak[0], peak[1]);
}

/* Room noise just above the gate must not be amplified into full bars. */
static void test_near_floor_not_blown_up(void)
{
    dsp_config c = dsp_config_default();
    vis_dsp *d = dsp_create(&c);
    float *w = calloc(c.fft_size, sizeof(float));
    long pos = 0;
    sine_ctx s = { 500, 0.0005f };   /* about -69 dBFS RMS: just over the -70 gate */
    last_ctx lc;
    run(d, &c, sig_sine, &s, 3.0, &pos, w, keep_last, &lc);
    float mx = lc.last.bands[argmax(lc.last.bands, lc.last.num_bands)];
    CHECK(!lc.last.silent, "not gated");
    CHECK(mx < 0.85f, "near-floor tone stays below full scale (%.2f)", mx);
    free(w);
    dsp_destroy(d);
}

static void test_kick_onsets(void)
{
    dsp_config c = dsp_config_default();
    vis_dsp *d = dsp_create(&c);
    float *w = calloc(c.fft_size, sizeof(float));
    long pos = 0;
    kick_ctx k = { 0.5f };
    last_ctx lc;
    run(d, &c, sig_kicks, &k, 8.0, &pos, w, keep_last, &lc);
    uint32_t bass = lc.last.onsets[VIS_GROUP_BASS];
    CHECK(bass >= 14 && bass <= 17, "16 kicks -> %u bass onsets", bass);
    CHECK(lc.last.onsets[VIS_GROUP_TREBLE] <= bass / 2, "kicks shouldn't fire treble much (%u)",
          lc.last.onsets[VIS_GROUP_TREBLE]);
    free(w);
    dsp_destroy(d);
}

static void test_hat_onsets(void)
{
    dsp_config c = dsp_config_default();
    vis_dsp *d = dsp_create(&c);
    float *w = calloc(c.fft_size, sizeof(float));
    long pos = 0;
    hat_ctx h = { 0.25f, 0, 0 };
    last_ctx lc;
    run(d, &c, sig_hats, &h, 8.0, &pos, w, keep_last, &lc);
    uint32_t treble = lc.last.onsets[VIS_GROUP_TREBLE];
    CHECK(treble >= 28 && treble <= 33, "32 hats -> %u treble onsets", treble);
    CHECK(lc.last.onsets[VIS_GROUP_BASS] <= treble / 4, "hats shouldn't fire bass much (%u)",
          lc.last.onsets[VIS_GROUP_BASS]);
    free(w);
    dsp_destroy(d);
}

/* Kick every 0.5 s and hat every 0.25 s, offset so they never coincide:
 * each group should count its own instrument. */
typedef struct { kick_ctx k; hat_ctx h; } mix_ctx;
static float sig_mix(long i, void *ctx)
{
    mix_ctx *m = ctx;
    return sig_kicks(i, &m->k) + sig_hats(i + 6000, &m->h);   /* hats 125 ms late */
}

static void test_kick_and_hat_together(void)
{
    dsp_config c = dsp_config_default();
    vis_dsp *d = dsp_create(&c);
    float *w = calloc(c.fft_size, sizeof(float));
    long pos = 0;
    mix_ctx m = { { 0.5f }, { 0.25f, 0, 0 } };
    last_ctx lc;
    run(d, &c, sig_mix, &m, 8.0, &pos, w, keep_last, &lc);
    uint32_t bass = lc.last.onsets[VIS_GROUP_BASS], treble = lc.last.onsets[VIS_GROUP_TREBLE];
    CHECK(bass >= 14 && bass <= 18, "16 kicks in a mix -> %u bass onsets", bass);
    CHECK(treble >= 26 && treble <= 34, "32 hats in a mix -> %u treble onsets", treble);
    free(w);
    dsp_destroy(d);
}

static void test_bad_config_rejected(void)
{
    dsp_config c = dsp_config_default();
    c.num_bands = VIS_MAX_BANDS + 1;
    CHECK(dsp_create(&c) == NULL, "too many bands");
    c = dsp_config_default();
    c.fmax = 30000;
    CHECK(dsp_create(&c) == NULL, "fmax above Nyquist");
}

int main(void)
{
    RUN(test_sine_lands_in_right_band);
    RUN(test_groups_and_centroid);
    RUN(test_silence);
    RUN(test_agc_quiet_and_loud);
    RUN(test_near_floor_not_blown_up);
    RUN(test_kick_onsets);
    RUN(test_hat_onsets);
    RUN(test_kick_and_hat_together);
    RUN(test_bad_config_rejected);
    return TEST_SUMMARY();
}
