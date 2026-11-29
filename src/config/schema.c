#include "config/schema.h"

#include <string.h>

#define N(a) ((int)(sizeof(a) / sizeof((a)[0])))

static const char *const BAR_STYLES[] = { "straight", "mirrored", "centered", NULL };
static const char *const BAR_COLOR[] = { "height", "frequency", NULL };
static const char *const FIT[] = { "cover", "contain", NULL };
static const char *const SCROLL[] = { "down", "left", NULL };
static const char *const TRANSITIONS[] = { "fade", "zoom", "glitch", NULL };
static const char *const PARTICLE_LAYOUT[] = { "spread", "center", NULL };
static const char *const VU_STYLE[] = { "analog", "led", NULL };

static const param_def P_BARS[] = {
    { "style", "Style", P_ENUM, 0, 2, 0, 1, BAR_STYLES },
    { "gap", "Gap between bars", P_FLOAT, 0, 0.8f, 0.25f, 0.05f, NULL },
    { "height", "Max height", P_FLOAT, 0.2f, 1, 0.9f, 0.05f, NULL },
    { "color_by", "Color by", P_ENUM, 0, 1, 0, 1, BAR_COLOR },
    { "peak_caps", "Peak caps", P_BOOL, 0, 1, 1, 1, NULL },
    { "cap_fall", "Cap fall speed", P_FLOAT, 0.1f, 3, 0.6f, 0.1f, NULL },
    { "glow", "Beat glow", P_FLOAT, 0, 1, 0.4f, 0.05f, NULL },
};
static const param_def P_SCOPE[] = {
    { "thickness", "Line thickness", P_FLOAT, 1, 20, 4, 0.5f, NULL },
    { "bass_thickness", "Bass thickens line", P_FLOAT, 0, 1, 0.6f, 0.05f, NULL },
    { "glow", "Treble glow", P_FLOAT, 0, 1, 0.6f, 0.05f, NULL },
    { "amplitude", "Amplitude", P_FLOAT, 0.1f, 1, 0.6f, 0.05f, NULL },
    { "mirror", "Mirror", P_BOOL, 0, 1, 0, 1, NULL },
};
static const param_def P_RADIAL[] = {
    { "radius", "Inner radius", P_FLOAT, 0.05f, 0.5f, 0.2f, 0.01f, NULL },
    { "length", "Spike length", P_FLOAT, 0.05f, 0.6f, 0.28f, 0.01f, NULL },
    { "gap", "Gap between spikes", P_FLOAT, 0, 0.8f, 0.3f, 0.05f, NULL },
    { "spin", "Spin (mids)", P_FLOAT, 0, 2, 0.4f, 0.05f, NULL },
    { "pulse", "Bass pulse", P_FLOAT, 0, 1, 0.5f, 0.05f, NULL },
};
static const param_def P_SPECTROGRAM[] = {
    { "seconds", "Seconds shown", P_FLOAT, 2, 30, 10, 1, NULL },
    { "direction", "Scroll", P_ENUM, 0, 1, 0, 1, SCROLL },
    { "contrast", "Contrast", P_FLOAT, 0.5f, 3, 1.3f, 0.1f, NULL },
};
static const param_def P_VIDEO[] = {
    { "fit", "Fit", P_ENUM, 0, 1, 0, 1, FIT },
    { "speed", "Playback speed", P_FLOAT, 0.25f, 2, 1, 0.05f, NULL },
};
static const param_def P_IMAGE[] = {
    { "fit", "Fit", P_ENUM, 0, 1, 0, 1, FIT },
    { "drift", "Slow pan and zoom", P_FLOAT, 0, 1, 0.3f, 0.05f, NULL },
};
static const param_def P_SLIDESHOW[] = {
    { "hold", "Seconds per image", P_FLOAT, 2, 120, 10, 1, NULL },
    { "on_beat", "Change on a bass beat", P_BOOL, 0, 1, 1, 1, NULL },
    { "transition", "Transition", P_ENUM, 0, 2, 0, 1, TRANSITIONS },
    { "transition_s", "Transition time", P_FLOAT, 0.2f, 3, 0.8f, 0.1f, NULL },
    { "fit", "Fit", P_ENUM, 0, 1, 0, 1, FIT },
};
static const param_def P_TUNNEL[] = {
    { "zoom", "Zoom (bass)", P_FLOAT, 0, 1, 0.5f, 0.05f, NULL },
    { "spin", "Spin (mids)", P_FLOAT, 0, 1, 0.4f, 0.05f, NULL },
    { "warp", "Warp (treble)", P_FLOAT, 0, 1, 0.4f, 0.05f, NULL },
    { "trail", "Trail length", P_FLOAT, 0.5f, 0.99f, 0.9f, 0.01f, NULL },
    { "ring", "Spectrum ring size", P_FLOAT, 0.05f, 0.6f, 0.25f, 0.01f, NULL },
};
static const param_def P_PARTICLES[] = {
    { "count", "Max particles", P_INT, 200, 4000, 1500, 100, NULL },
    { "size", "Size", P_FLOAT, 1, 16, 5, 0.5f, NULL },
    { "speed", "Speed", P_FLOAT, 0.1f, 3, 1, 0.1f, NULL },
    { "burst", "Beat bursts", P_FLOAT, 0, 1, 0.6f, 0.05f, NULL },
    { "gravity", "Gravity", P_FLOAT, -1, 1, 0, 0.05f, NULL },
    { "layout", "Emitters", P_ENUM, 0, 1, 0, 1, PARTICLE_LAYOUT },
};
static const param_def P_LISSAJOUS[] = {
    { "delay", "Delay (samples)", P_INT, 1, 200, 12, 1, NULL },
    { "trails", "Trails", P_INT, 1, 12, 6, 1, NULL },
    { "thickness", "Line thickness", P_FLOAT, 1, 10, 2.5f, 0.5f, NULL },
    { "zoom", "Size", P_FLOAT, 0.2f, 1.5f, 0.8f, 0.05f, NULL },
    { "spin", "Spin", P_FLOAT, 0, 1, 0.15f, 0.05f, NULL },
};
static const param_def P_VU[] = {
    { "style", "Style", P_ENUM, 0, 1, 0, 1, VU_STYLE },
    { "peak_hold", "Peak hold (s)", P_FLOAT, 0, 5, 1.5f, 0.1f, NULL },
    { "damping", "Needle damping", P_FLOAT, 0.05f, 1, 0.3f, 0.05f, NULL },
};

const mode_info MODES[MODE_COUNT] = {
    [MODE_BARS] = { "bars", "Bars", "One bar per frequency band", MEDIA_NONE, 0, P_BARS, N(P_BARS) },
    [MODE_SCOPE] = { "scope", "Oscilloscope", "Waveform; bass thickens, treble glows", MEDIA_NONE, 0, P_SCOPE, N(P_SCOPE) },
    [MODE_RADIAL] = { "radial", "Radial ring", "Spectrum around a circle", MEDIA_NONE, 0, P_RADIAL, N(P_RADIAL) },
    [MODE_SPECTROGRAM] = { "spectrogram", "Spectrogram", "The spectrum scrolling over time", MEDIA_NONE, 0, P_SPECTROGRAM, N(P_SPECTROGRAM) },
    [MODE_VIDEO_FX] = { "video", "Video FX", "A looping clip with audio-driven effects", MEDIA_VIDEO, 1, P_VIDEO, N(P_VIDEO) },
    [MODE_IMAGE_FX] = { "image", "Image FX", "A still image with audio-driven effects", MEDIA_IMAGE, 1, P_IMAGE, N(P_IMAGE) },
    [MODE_SLIDESHOW] = { "slideshow", "Slideshow FX", "Images changing on the beat, with effects", MEDIA_SLIDESHOW, 1, P_SLIDESHOW, N(P_SLIDESHOW) },
    [MODE_TUNNEL] = { "tunnel", "Feedback tunnel", "Zooming, spinning trails", MEDIA_NONE, 0, P_TUNNEL, N(P_TUNNEL) },
    [MODE_PARTICLES] = { "particles", "Particles", "Each frequency range sprays its own particles", MEDIA_NONE, 0, P_PARTICLES, N(P_PARTICLES) },
    [MODE_LISSAJOUS] = { "lissajous", "Lissajous", "Phase plot of the waveform", MEDIA_NONE, 0, P_LISSAJOUS, N(P_LISSAJOUS) },
    [MODE_VU] = { "vu", "VU meters", "Seven meters, one per frequency range", MEDIA_NONE, 0, P_VU, N(P_VU) },
};

const effect_info EFFECTS[FX_COUNT] = {
    [FX_ZOOM] = { "zoom", "Zoom pulse", "Pushes in on the beat", 1, 0.5f, DRV_BASS_BEAT, 0 },
    [FX_RGB_SPLIT] = { "rgb_split", "RGB split", "Separates color channels", 1, 0.4f, DRV_TREBLE, 1 },
    [FX_GLITCH] = { "glitch", "Glitch slices", "Shifts horizontal slices", 0, 0.5f, DRV_MID_BEAT, 1 },
    [FX_KALEIDO] = { "kaleidoscope", "Kaleidoscope", "Mirrored segments that turn", 0, 0.5f, DRV_MID, 1 },
    [FX_DISPLACE] = { "displace", "Spectrum displacement", "Rows bend with their band's level", 0, 0.4f, DRV_SPECTRUM, 1 },
    [FX_SHAKE] = { "shake", "Shake", "Camera shake", 0, 0.3f, DRV_BASS_BEAT, 1 },
    [FX_VIGNETTE] = { "vignette", "Vignette pulse", "Dark edges that breathe", 1, 0.5f, DRV_BASS, 0 },
    [FX_EDGE_GLOW] = { "edge_glow", "Edge glow", "Outlines light up", 0, 0.5f, DRV_TREBLE, 1 },
    [FX_HUE] = { "hue", "Hue shift", "Colors rotate", 0, 0.3f, DRV_CENTROID, 0 },
    [FX_OVERLAY] = { "overlay", "Spectrum overlay", "Bars drawn over the picture", 1, 0.5f, DRV_SPECTRUM, 0 },
    [FX_LIGHT_LEAK] = { "light_leak", "Light leaks", "Soft colored light drifting in from the corners", 0, 0.5f, DRV_LEVEL, 0 },
    [FX_COLOR] = { "color", "Color glow", "Richer color when it's loud, warmer or cooler with the music", 0, 0.4f, DRV_LEVEL, 0 },
    [FX_FRAME] = { "frame", "Spectrum frame", "The spectrum around the edges, away from the subject", 0, 0.5f, DRV_SPECTRUM, 0 },
    [FX_BOKEH] = { "bokeh", "Bokeh", "Out-of-focus lights that drift and pop on the hi-hats", 0, 0.5f, DRV_TREBLE_BEAT, 0 },
};

/* Every effect is listed in each preset so applying one gives a predictable look. */
const preset_info PRESETS[PRESET_COUNT] = {
    { "portrait", "Portrait", "Gentle, made for photos of people: faces stay untouched",
      "{\"effects\":{"
      "\"zoom\":{\"enabled\":true,\"strength\":0.22,\"driver\":\"bass_beat\"},"
      "\"rgb_split\":{\"enabled\":false},\"glitch\":{\"enabled\":false},\"kaleidoscope\":{\"enabled\":false},"
      "\"displace\":{\"enabled\":false},\"shake\":{\"enabled\":false},"
      "\"vignette\":{\"enabled\":true,\"strength\":0.45,\"driver\":\"bass\"},"
      "\"edge_glow\":{\"enabled\":false},\"hue\":{\"enabled\":false},\"overlay\":{\"enabled\":false},"
      "\"light_leak\":{\"enabled\":true,\"strength\":0.5,\"driver\":\"level\"},"
      "\"color\":{\"enabled\":true,\"strength\":0.4,\"driver\":\"level\"},"
      "\"frame\":{\"enabled\":true,\"strength\":0.35,\"driver\":\"spectrum\"},"
      "\"bokeh\":{\"enabled\":true,\"strength\":0.5,\"driver\":\"treble_beat\"}},"
      "\"protect\":{\"enabled\":true},\"modes\":{\"image\":{\"drift\":0.3}}}" },
    { "calm", "Calm", "Barely-there movement for quiet listening",
      "{\"effects\":{"
      "\"zoom\":{\"enabled\":true,\"strength\":0.12,\"driver\":\"bass_beat\"},"
      "\"rgb_split\":{\"enabled\":false},\"glitch\":{\"enabled\":false},\"kaleidoscope\":{\"enabled\":false},"
      "\"displace\":{\"enabled\":false},\"shake\":{\"enabled\":false},"
      "\"vignette\":{\"enabled\":true,\"strength\":0.3,\"driver\":\"bass\"},"
      "\"edge_glow\":{\"enabled\":false},\"hue\":{\"enabled\":false},\"overlay\":{\"enabled\":false},"
      "\"light_leak\":{\"enabled\":true,\"strength\":0.35,\"driver\":\"level\"},"
      "\"color\":{\"enabled\":true,\"strength\":0.25,\"driver\":\"level\"},"
      "\"frame\":{\"enabled\":true,\"strength\":0.3,\"driver\":\"spectrum\"},"
      "\"bokeh\":{\"enabled\":true,\"strength\":0.25,\"driver\":\"treble_beat\"}},"
      "\"protect\":{\"enabled\":true}}" },
    { "party", "Party", "Everything bold, distortion included",
      "{\"effects\":{"
      "\"zoom\":{\"enabled\":true,\"strength\":0.6,\"driver\":\"bass_beat\"},"
      "\"rgb_split\":{\"enabled\":true,\"strength\":0.5,\"driver\":\"treble\"},"
      "\"glitch\":{\"enabled\":true,\"strength\":0.5,\"driver\":\"mid_beat\"},"
      "\"kaleidoscope\":{\"enabled\":false},"
      "\"displace\":{\"enabled\":true,\"strength\":0.4,\"driver\":\"spectrum\"},"
      "\"shake\":{\"enabled\":true,\"strength\":0.4,\"driver\":\"bass_beat\"},"
      "\"vignette\":{\"enabled\":true,\"strength\":0.5,\"driver\":\"bass\"},"
      "\"edge_glow\":{\"enabled\":true,\"strength\":0.4,\"driver\":\"treble\"},"
      "\"hue\":{\"enabled\":true,\"strength\":0.3,\"driver\":\"centroid\"},"
      "\"overlay\":{\"enabled\":true,\"strength\":0.6,\"driver\":\"spectrum\"},"
      "\"light_leak\":{\"enabled\":true,\"strength\":0.4,\"driver\":\"level\"},"
      "\"color\":{\"enabled\":true,\"strength\":0.5,\"driver\":\"level\"},"
      "\"frame\":{\"enabled\":true,\"strength\":0.6,\"driver\":\"spectrum\"},"
      "\"bokeh\":{\"enabled\":true,\"strength\":0.4,\"driver\":\"treble_beat\"}},"
      "\"protect\":{\"enabled\":false}}" },
    { "clean", "No effects", "Just the picture",
      "{\"effects\":{"
      "\"zoom\":{\"enabled\":false},\"rgb_split\":{\"enabled\":false},\"glitch\":{\"enabled\":false},"
      "\"kaleidoscope\":{\"enabled\":false},\"displace\":{\"enabled\":false},\"shake\":{\"enabled\":false},"
      "\"vignette\":{\"enabled\":false},\"edge_glow\":{\"enabled\":false},\"hue\":{\"enabled\":false},"
      "\"overlay\":{\"enabled\":false},\"light_leak\":{\"enabled\":false},\"color\":{\"enabled\":false},"
      "\"frame\":{\"enabled\":false},\"bokeh\":{\"enabled\":false}}}" },
};

const char *const DRIVER_IDS[DRV_COUNT + 1] = {
    "bass", "mid", "treble", "bass_beat", "mid_beat", "treble_beat", "level", "centroid", "spectrum", NULL,
};
const char *const DRIVER_NAMES[DRV_COUNT] = {
    "Bass", "Mids", "Treble", "Bass beats", "Mid beats", "Treble beats", "Loudness", "Brightness", "Full spectrum",
};

int mode_index(const char *id)
{
    for (int i = 0; i < MODE_COUNT; i++)
        if (strcmp(MODES[i].id, id) == 0) return i;
    return -1;
}

int effect_index(const char *id)
{
    for (int i = 0; i < FX_COUNT; i++)
        if (strcmp(EFFECTS[i].id, id) == 0) return i;
    return -1;
}

int driver_index(const char *id)
{
    for (int i = 0; i < DRV_COUNT; i++)
        if (strcmp(DRIVER_IDS[i], id) == 0) return i;
    return -1;
}

int param_index(int mode, const char *key)
{
    for (int i = 0; i < MODES[mode].nparams; i++)
        if (strcmp(MODES[mode].params[i].key, key) == 0) return i;
    return -1;
}
