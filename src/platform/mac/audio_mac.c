/* Mac dev audio input via miniaudio:
 *   default      capture the Mac's microphone (mono, 48 kHz)
 *   --file PATH  play a WAV/MP3/FLAC file through the speakers and analyze it
 */
#include "platform/platform.h"

#include <stdio.h>
#include <string.h>

#define MA_NO_RUNTIME_LINKING
#include "miniaudio.h"

static ma_device  g_device;
static ma_decoder g_decoder;
static int        g_have_device, g_have_decoder;
static vis_ring  *g_ring;
static int        g_mute;

static void on_capture(ma_device *dev, void *out, const void *in, ma_uint32 frames)
{
    (void)dev; (void)out;
    ring_write(g_ring, (const float *)in, frames);
}

static void on_playback(ma_device *dev, void *out, const void *in, ma_uint32 frames)
{
    (void)dev; (void)in;
    float *o = (float *)out;
    ma_uint64 got = 0;
    ma_decoder_read_pcm_frames(&g_decoder, o, frames, &got);
    if (got < frames) {                      /* loop the file */
        ma_decoder_seek_to_pcm_frame(&g_decoder, 0);
        ma_uint64 more = 0;
        ma_decoder_read_pcm_frames(&g_decoder, o + got * 2, frames - got, &more);
        got += more;
    }
    for (ma_uint64 i = got; i < frames; i++)
        o[i * 2] = o[i * 2 + 1] = 0.0f;

    float mono[1024];
    for (ma_uint32 done = 0; done < frames;) {
        ma_uint32 n = frames - done;
        if (n > 1024) n = 1024;
        for (ma_uint32 i = 0; i < n; i++)
            mono[i] = 0.5f * (o[(done + i) * 2] + o[(done + i) * 2 + 1]);
        ring_write(g_ring, mono, n);
        done += n;
    }
    if (g_mute)
        memset(o, 0, sizeof(float) * frames * 2);
}

int plat_audio_start(const plat_opts *opts, vis_ring *ring)
{
    g_ring = ring;
    g_mute = opts->mute;
    ma_device_config cfg;

    if (opts->audio_file) {
        ma_decoder_config dc = ma_decoder_config_init(ma_format_f32, 2, VIS_SAMPLE_RATE);
        if (ma_decoder_init_file(opts->audio_file, &dc, &g_decoder) != MA_SUCCESS) {
            fprintf(stderr, "audio: cannot open %s\n", opts->audio_file);
            return -1;
        }
        g_have_decoder = 1;
        cfg = ma_device_config_init(ma_device_type_playback);
        cfg.playback.format = ma_format_f32;
        cfg.playback.channels = 2;
        cfg.dataCallback = on_playback;
    } else {
        cfg = ma_device_config_init(ma_device_type_capture);
        cfg.capture.format = ma_format_f32;
        cfg.capture.channels = 1;
        cfg.dataCallback = on_capture;
    }
    cfg.sampleRate = VIS_SAMPLE_RATE;
    cfg.periodSizeInMilliseconds = 5;

    if (ma_device_init(NULL, &cfg, &g_device) != MA_SUCCESS) {
        fprintf(stderr, "audio: cannot open %s device\n", opts->audio_file ? "playback" : "capture");
        return -1;
    }
    g_have_device = 1;
    if (ma_device_start(&g_device) != MA_SUCCESS) {
        fprintf(stderr, "audio: cannot start device\n");
        return -1;
    }
    fprintf(stderr, "audio: %s\n", opts->audio_file ? opts->audio_file : "microphone");
    return 0;
}

void plat_audio_stop(void)
{
    if (g_have_device) ma_device_uninit(&g_device);
    if (g_have_decoder) ma_decoder_uninit(&g_decoder);
    g_have_device = g_have_decoder = 0;
}
