#include "audio/dsp.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "kiss_fftr.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

struct vis_dsp {
    dsp_config c;
    kiss_fftr_cfg fft;
    int nbins;
    float *win, *in, *power;
    kiss_fft_cpx *spec;
    float power_scale;
    float gain;                      /* linear input gain */

    /* band layout, in FFT-bin units */
    float lo[VIS_MAX_BANDS], hi[VIS_MAX_BANDS], center[VIS_MAX_BANDS], hz[VIS_MAX_BANDS];
    int   group_of[VIS_MAX_BANDS];
    int   group_n[VIS_GROUP_COUNT];

    /* state */
    double t;
    uint64_t seq;
    float ref_db[VIS_MAX_BANDS];     /* per-band AGC reference */
    float global_ref_db;
    float norm_prev[VIS_MAX_BANDS];  /* unsmoothed normalized levels, previous hop */
    float smooth[VIS_MAX_BANDS];
    float group_prev[VIS_GROUP_COUNT];
    float flux_mean[VIS_GROUP_COUNT], flux_var[VIS_GROUP_COUNT];
    double last_onset[VIS_GROUP_COUNT];
    float pulse[VIS_GROUP_COUNT];
    uint32_t onsets[VIS_GROUP_COUNT];
    float centroid;
    float rms_ref_db;
    float wave_peak;
};

dsp_config dsp_config_default(void)
{
    dsp_config c = {
        .sample_rate = 48000,
        .fft_size = 2048,
        .hop = 512,
        .num_bands = 64,
        .fmin = 30.0f,
        .fmax = 16000.0f,
        .attack_s = 0.012f,
        .release_s = 0.20f,
        .range_db = 40.0f,
        .agc_decay_db_s = 3.0f,
        .band_agc = 0.5f,
        .max_boost_db = 24.0f,
        .noise_floor_db = -70.0f,
        .agc_headroom_db = 20.0f,
        .onset_k = 1.8f,
        .onset_min_flux = 0.06f,
        .onset_min_level = 0.25f,
        .onset_refractory_s = 0.12f,
        .pulse_decay_s = 0.15f,
        .bass_max_hz = 250.0f,
        .mid_max_hz = 2000.0f,
    };
    return c;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

vis_dsp *dsp_create(const dsp_config *cfg)
{
    if (cfg->fft_size < VIS_WAVE_LEN || (cfg->fft_size & 1) || cfg->hop <= 0 ||
        cfg->num_bands < 1 || cfg->num_bands > VIS_MAX_BANDS ||
        cfg->fmin <= 0 || cfg->fmax <= cfg->fmin || cfg->fmax > cfg->sample_rate / 2)
        return NULL;

    vis_dsp *d = calloc(1, sizeof *d);
    if (!d) return NULL;
    d->c = *cfg;
    int n = cfg->fft_size;
    d->nbins = n / 2 + 1;
    d->fft = kiss_fftr_alloc(n, 0, NULL, NULL);
    d->win = malloc(sizeof(float) * n);
    d->in = malloc(sizeof(float) * n);
    d->power = malloc(sizeof(float) * d->nbins);
    d->spec = malloc(sizeof(kiss_fft_cpx) * d->nbins);
    if (!d->fft || !d->win || !d->in || !d->power || !d->spec) {
        dsp_destroy(d);
        return NULL;
    }

    /* Hann window. Scale power so a full-scale sine reads 0 dB. */
    double wsum = 0;
    for (int i = 0; i < n; i++) {
        d->win[i] = 0.5f - 0.5f * cosf(2.0f * (float)M_PI * i / (n - 1));
        wsum += d->win[i];
    }
    d->power_scale = (float)(4.0 / (wsum * wsum));
    d->gain = powf(10.0f, cfg->gain_db / 20.0f);

    /* Log-spaced bands. */
    float bin_hz = (float)cfg->sample_rate / n;
    float ratio = cfg->fmax / cfg->fmin;
    for (int b = 0; b < cfg->num_bands; b++) {
        float flo = cfg->fmin * powf(ratio, (float)b / cfg->num_bands);
        float fhi = cfg->fmin * powf(ratio, (float)(b + 1) / cfg->num_bands);
        float fc = sqrtf(flo * fhi);
        d->lo[b] = flo / bin_hz;
        d->hi[b] = fhi / bin_hz;
        d->center[b] = fc / bin_hz;
        d->hz[b] = fc;
        int g = fc < cfg->bass_max_hz ? VIS_GROUP_BASS
              : fc < cfg->mid_max_hz  ? VIS_GROUP_MID
              : VIS_GROUP_TREBLE;
        d->group_of[b] = g;
        d->group_n[g]++;
        d->ref_db[b] = cfg->noise_floor_db;
    }
    d->global_ref_db = cfg->noise_floor_db + cfg->agc_headroom_db;
    d->rms_ref_db = cfg->noise_floor_db + cfg->agc_headroom_db;
    d->centroid = 0.5f;
    for (int g = 0; g < VIS_GROUP_COUNT; g++)
        d->last_onset[g] = -1e9;
    return d;
}

void dsp_destroy(vis_dsp *d)
{
    if (!d) return;
    kiss_fftr_free(d->fft);
    free(d->win);
    free(d->in);
    free(d->power);
    free(d->spec);
    free(d);
}

/* Power in one band: sum of bins for wide bands, interpolated density for bands
 * narrower than ~1.5 bins (low frequencies, where bins are coarse). */
static float band_power(const vis_dsp *d, int b)
{
    float width = d->hi[b] - d->lo[b];
    if (width < 1.5f) {
        float k = d->center[b];
        int i = (int)k;
        float f = k - i;
        if (i + 1 >= d->nbins) return d->power[d->nbins - 1];
        return d->power[i] * (1.0f - f) + d->power[i + 1] * f;
    }
    int k0 = (int)ceilf(d->lo[b]);
    int k1 = (int)ceilf(d->hi[b]);
    if (k1 > d->nbins) k1 = d->nbins;
    float s = 0;
    for (int k = k0; k < k1; k++)
        s += d->power[k];
    return s;
}

void dsp_process(vis_dsp *d, const float *window, audio_frame *out)
{
    const dsp_config *c = &d->c;
    const int n = c->fft_size, nb = c->num_bands;
    const float dt = (float)c->hop / c->sample_rate;
    d->t += dt;
    d->seq++;

    /* RMS of the newest hop decides silence. */
    const float gain = d->gain;
    double acc = 0;
    float peak = 0;
    for (int i = n - c->hop; i < n; i++) {
        float s = window[i] * gain;
        acc += (double)s * s;
        float a = fabsf(s);
        if (a > peak) peak = a;
    }
    float rms_db = 10.0f * log10f((float)(acc / c->hop) + 1e-12f);
    int silent = rms_db < c->noise_floor_db;

    /* Spectrum. */
    for (int i = 0; i < n; i++)
        d->in[i] = window[i] * gain * d->win[i];
    kiss_fftr(d->fft, d->in, d->spec);
    for (int k = 0; k < d->nbins; k++)
        d->power[k] = (d->spec[k].r * d->spec[k].r + d->spec[k].i * d->spec[k].i) * d->power_scale;

    float db[VIS_MAX_BANDS];
    float frame_max_db = -200.0f;
    for (int b = 0; b < nb; b++) {
        db[b] = 10.0f * log10f(band_power(d, b) + 1e-12f);
        if (db[b] > frame_max_db) frame_max_db = db[b];
    }

    /* AGC, two layers. References freeze during silence.
     *  1. Global: the loudest band's recent peak sets full scale, so quiet rooms
     *     and loud parties both fill the display.
     *  2. Per band: a band that has been quieter than the loudest one gets part
     *     (band_agc) of that deficit made up, capped at max_boost_db. Treble stays
     *     visible next to heavy bass, but the spectrum keeps its shape: a pure
     *     tone is still a peak, not a plateau. */
    float decay = c->agc_decay_db_s * dt;
    float floor_ref = c->noise_floor_db + c->agc_headroom_db;
    if (!silent) {
        d->global_ref_db = fmaxf(frame_max_db, fmaxf(d->global_ref_db - decay, floor_ref));
        d->rms_ref_db = fmaxf(rms_db, fmaxf(d->rms_ref_db - decay, floor_ref));
        for (int b = 0; b < nb; b++)
            d->ref_db[b] = fmaxf(db[b], fmaxf(d->ref_db[b] - decay, c->noise_floor_db - 20.0f));
    }

    float norm[VIS_MAX_BANDS];
    for (int b = 0; b < nb; b++) {
        float deficit = clampf(d->global_ref_db - d->ref_db[b], 0.0f, c->max_boost_db);
        float ref = d->global_ref_db - c->band_agc * deficit;
        norm[b] = silent ? 0.0f : clampf((db[b] - (ref - c->range_db)) / c->range_db, 0.0f, 1.0f);
    }

    /* Smoothing: fast attack, slow release. */
    float a_att = 1.0f - expf(-dt / c->attack_s);
    float a_rel = 1.0f - expf(-dt / c->release_s);
    for (int b = 0; b < nb; b++) {
        float a = norm[b] > d->smooth[b] ? a_att : a_rel;
        d->smooth[b] += (norm[b] - d->smooth[b]) * a;
    }

    /* Overall spectral flux (positive per-band change), reported to modes. */
    float total_flux = 0;
    float gnorm[VIS_GROUP_COUNT] = {0};
    for (int b = 0; b < nb; b++) {
        float diff = norm[b] - d->norm_prev[b];
        if (diff > 0)
            total_flux += diff;
        d->norm_prev[b] = norm[b];
        gnorm[d->group_of[b]] += norm[b];
    }

    /* Onsets per group: rises in the group's mean (unsmoothed) level. Using the
     * mean rather than summing each band's rise averages out the random
     * flicker of quiet bands, which otherwise fires false beats. */
    float gflux[VIS_GROUP_COUNT], glevel[VIS_GROUP_COUNT];
    for (int g = 0; g < VIS_GROUP_COUNT; g++) {
        float m = d->group_n[g] ? gnorm[g] / d->group_n[g] : 0.0f;
        gflux[g] = fmaxf(0.0f, m - d->group_prev[g]);
        glevel[g] = m;
        d->group_prev[g] = m;
    }
    float pdecay = expf(-dt / c->pulse_decay_s);
    float stat_a = 1.0f - expf(-dt / 1.0f);
    for (int g = 0; g < VIS_GROUP_COUNT; g++) {
        d->pulse[g] *= pdecay;
        if (d->group_n[g] == 0) continue;
        float f = gflux[g];
        float thresh = d->flux_mean[g] + c->onset_k * sqrtf(d->flux_var[g]);
        if (!silent && f > thresh && f > c->onset_min_flux && glevel[g] >= c->onset_min_level &&
            d->t - d->last_onset[g] >= c->onset_refractory_s) {
            d->pulse[g] = 1.0f;
            d->onsets[g]++;
            d->last_onset[g] = d->t;
        }
        float dev = f - d->flux_mean[g];
        d->flux_mean[g] += stat_a * dev;
        d->flux_var[g] = (1.0f - stat_a) * (d->flux_var[g] + stat_a * dev * dev);
    }

    /* Centroid over the smoothed bands, itself smoothed. */
    float wsum = 0, isum = 0;
    for (int b = 0; b < nb; b++) {
        wsum += d->smooth[b];
        isum += d->smooth[b] * b;
    }
    if (wsum > 1e-3f && nb > 1) {
        float target = isum / wsum / (nb - 1);
        d->centroid += (target - d->centroid) * (1.0f - expf(-dt / 0.2f));
    }

    /* Waveform, normalized by a slowly decaying peak. */
    float wave_floor = 4.0f * powf(10.0f, c->noise_floor_db / 20.0f);
    d->wave_peak = fmaxf(peak, fmaxf(d->wave_peak * expf(-dt / 1.0f), wave_floor));
    float inv = gain / d->wave_peak;
    for (int i = 0; i < VIS_WAVE_LEN; i++)
        out->wave[i] = clampf(window[n - VIS_WAVE_LEN + i] * inv, -1.0f, 1.0f);

    /* Publish. */
    out->seq = d->seq;
    out->time = d->t;
    out->num_bands = nb;
    float gsum[VIS_GROUP_COUNT] = {0};
    for (int b = 0; b < nb; b++) {
        out->bands[b] = d->smooth[b];
        out->band_hz[b] = d->hz[b];
        gsum[d->group_of[b]] += d->smooth[b];
    }
    for (int g = 0; g < VIS_GROUP_COUNT; g++) {
        out->group[g] = d->group_n[g] ? gsum[g] / d->group_n[g] : 0.0f;
        out->pulse[g] = d->pulse[g];
        out->onsets[g] = d->onsets[g];
    }
    out->centroid = d->centroid;
    out->flux = clampf(total_flux / nb * 4.0f, 0.0f, 1.0f);
    out->level = silent ? 0.0f : clampf((rms_db - (d->rms_ref_db - 30.0f)) / 30.0f, 0.0f, 1.0f);
    out->silent = silent;
    out->rms_db = rms_db;
}
