/* Pi audio: ALSA capture from the I2S MEMS mic.
 *
 * I2S mics deliver 24-bit samples in 32-bit stereo frames, with the mic in the
 * left or right slot depending on its L/R pin. We open the device through
 * "plughw" (ALSA converts formats if needed), take one channel, remove DC
 * (some MEMS mics have a large offset), and push floats into the ring.
 * "auto" picks the first sound card that can capture.
 * Not hardware-tested yet; see PLAN.md milestone 2. */
#include "platform/platform.h"

#include <alsa/asoundlib.h>
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

static pthread_t g_thread;
static atomic_int g_run;
static snd_pcm_t *g_pcm;
static vis_ring *g_ring;
static int g_channel, g_channels;
static snd_pcm_format_t g_format;

#define PERIOD 256

static int find_capture_device(char *out, size_t n)
{
    int card = -1;
    while (snd_card_next(&card) == 0 && card >= 0) {
        char name[16];
        snprintf(name, sizeof name, "hw:%d", card);
        snd_ctl_t *ctl;
        if (snd_ctl_open(&ctl, name, 0) < 0) continue;
        int dev = -1;
        while (snd_ctl_pcm_next_device(ctl, &dev) == 0 && dev >= 0) {
            snd_pcm_info_t *info;
            snd_pcm_info_alloca(&info);
            snd_pcm_info_set_device(info, (unsigned)dev);
            snd_pcm_info_set_subdevice(info, 0);
            snd_pcm_info_set_stream(info, SND_PCM_STREAM_CAPTURE);
            if (snd_ctl_pcm_info(ctl, info) == 0) {
                snprintf(out, n, "plughw:%d,%d", card, dev);
                fprintf(stderr, "audio: found capture device %s (%s)\n", out, snd_pcm_info_get_name(info));
                snd_ctl_close(ctl);
                return 0;
            }
        }
        snd_ctl_close(ctl);
    }
    return -1;
}

static int configure(snd_pcm_t *pcm)
{
    snd_pcm_hw_params_t *hw;
    snd_pcm_hw_params_alloca(&hw);
    snd_pcm_hw_params_any(pcm, hw);
    snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED);
    g_format = SND_PCM_FORMAT_S32_LE;
    if (snd_pcm_hw_params_set_format(pcm, hw, g_format) < 0) {
        g_format = SND_PCM_FORMAT_S16_LE;
        if (snd_pcm_hw_params_set_format(pcm, hw, g_format) < 0) return -1;
    }
    g_channels = 2;
    if (snd_pcm_hw_params_set_channels(pcm, hw, 2) < 0) {
        g_channels = 1;
        if (snd_pcm_hw_params_set_channels(pcm, hw, 1) < 0) return -1;
    }
    unsigned rate = VIS_SAMPLE_RATE;
    snd_pcm_hw_params_set_rate_near(pcm, hw, &rate, NULL);
    if (rate != VIS_SAMPLE_RATE)
        fprintf(stderr, "audio: device runs at %u Hz, expected %d (frequencies will be off)\n", rate, VIS_SAMPLE_RATE);
    snd_pcm_uframes_t period = PERIOD, buffer = PERIOD * 8;
    snd_pcm_hw_params_set_period_size_near(pcm, hw, &period, NULL);
    snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &buffer);
    if (snd_pcm_hw_params(pcm, hw) < 0) return -1;
    return 0;
}

static void *capture_main(void *arg)
{
    (void)arg;
    int32_t raw32[PERIOD * 2];
    int16_t *raw16 = (int16_t *)raw32;
    float mono[PERIOD];
    float dc = 0.0f;
    const float dc_k = 1.0f - expf(-2.0f * 3.14159265f * 10.0f / VIS_SAMPLE_RATE);   /* ~10 Hz high-pass */
    int ch = g_channel < g_channels ? g_channel : 0;

    while (atomic_load(&g_run)) {
        snd_pcm_sframes_t n = snd_pcm_readi(g_pcm, raw32, PERIOD);
        if (n < 0) {
            if (n == -EPIPE) fprintf(stderr, "audio: overrun\n");
            if (snd_pcm_recover(g_pcm, (int)n, 1) < 0) {
                fprintf(stderr, "audio: capture failed: %s\n", snd_strerror((int)n));
                break;
            }
            continue;
        }
        for (snd_pcm_sframes_t i = 0; i < n; i++) {
            float s = g_format == SND_PCM_FORMAT_S32_LE
                ? raw32[i * g_channels + ch] / 2147483648.0f
                : raw16[i * g_channels + ch] / 32768.0f;
            dc += (s - dc) * dc_k;
            mono[i] = s - dc;
        }
        ring_write(g_ring, mono, (size_t)n);
    }
    return NULL;
}

int plat_audio_start(const plat_opts *opts, vis_ring *ring)
{
    char dev[96];
    if (!opts->audio_device || !*opts->audio_device || strcmp(opts->audio_device, "auto") == 0) {
        if (find_capture_device(dev, sizeof dev) != 0) {
            fprintf(stderr, "audio: no capture device found (is the I2S mic overlay enabled?)\n");
            return -1;
        }
    } else {
        snprintf(dev, sizeof dev, "%s", opts->audio_device);
    }
    int err = snd_pcm_open(&g_pcm, dev, SND_PCM_STREAM_CAPTURE, 0);
    if (err < 0) {
        fprintf(stderr, "audio: cannot open %s: %s\n", dev, snd_strerror(err));
        return -1;
    }
    if (configure(g_pcm) != 0) {
        fprintf(stderr, "audio: %s does not support a usable format\n", dev);
        snd_pcm_close(g_pcm);
        g_pcm = NULL;
        return -1;
    }
    g_ring = ring;
    g_channel = opts->audio_channel;
    atomic_store(&g_run, 1);
    if (pthread_create(&g_thread, NULL, capture_main, NULL) != 0) {
        snd_pcm_close(g_pcm);
        g_pcm = NULL;
        return -1;
    }
    fprintf(stderr, "audio: capturing from %s (%s, %d ch, using %s)\n", dev,
            g_format == SND_PCM_FORMAT_S32_LE ? "S32_LE" : "S16_LE", g_channels,
            g_channels == 2 ? (g_channel ? "right" : "left") : "mono");
    return 0;
}

void plat_audio_stop(void)
{
    if (!g_pcm) return;
    atomic_store(&g_run, 0);
    snd_pcm_drop(g_pcm);        /* unblocks snd_pcm_readi */
    pthread_join(g_thread, NULL);
    snd_pcm_close(g_pcm);
    g_pcm = NULL;
}
