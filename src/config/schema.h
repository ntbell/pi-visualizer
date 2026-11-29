/* The single description of every mode, mode setting, effect and effect driver.
 * The config file, validation and the dashboard's controls are all generated
 * from these tables, so a new setting is one line here. No GL in this file. */
#ifndef VIS_SCHEMA_H
#define VIS_SCHEMA_H

typedef enum { P_FLOAT, P_INT, P_BOOL, P_ENUM } param_type;

typedef struct {
    const char *key;
    const char *label;
    param_type type;
    float min, max, def, step;
    const char *const *options;     /* P_ENUM: NULL-terminated option names; value = index */
} param_def;

enum {
    MODE_BARS, MODE_SCOPE, MODE_RADIAL, MODE_SPECTROGRAM,
    MODE_VIDEO_FX, MODE_IMAGE_FX, MODE_SLIDESHOW,
    MODE_TUNNEL, MODE_PARTICLES, MODE_LISSAJOUS, MODE_VU,
    MODE_COUNT
};

enum { MEDIA_NONE, MEDIA_VIDEO, MEDIA_IMAGE, MEDIA_SLIDESHOW };

#define MAX_MODE_PARAMS 8

typedef struct {
    const char *id;
    const char *name;
    const char *desc;
    int media;                      /* MEDIA_* this mode needs */
    int effects;                    /* uses the effect stack */
    const param_def *params;
    int nparams;
} mode_info;

enum {
    FX_ZOOM, FX_RGB_SPLIT, FX_GLITCH, FX_KALEIDO, FX_DISPLACE,
    FX_SHAKE, FX_VIGNETTE, FX_EDGE_GLOW, FX_HUE, FX_OVERLAY,
    FX_LIGHT_LEAK, FX_COLOR, FX_FRAME, FX_BOKEH,
    FX_COUNT
};

enum {
    DRV_BASS, DRV_MID, DRV_TREBLE, DRV_BASS_BEAT, DRV_MID_BEAT, DRV_TREBLE_BEAT,
    DRV_LEVEL, DRV_CENTROID, DRV_SPECTRUM,
    DRV_COUNT
};

typedef struct {
    const char *id;
    const char *name;
    const char *desc;
    int default_enabled;
    float default_strength;         /* 0..1 */
    int default_driver;
    int distorts;                   /* moves pixels; kept out of the protect area */
} effect_info;

/* One-tap looks: a partial settings patch (JSON) applied by the dashboard. */
typedef struct {
    const char *id;
    const char *name;
    const char *desc;
    const char *patch;
} preset_info;

#define PRESET_COUNT 4
extern const preset_info PRESETS[PRESET_COUNT];

extern const mode_info   MODES[MODE_COUNT];
extern const effect_info EFFECTS[FX_COUNT];
extern const char *const DRIVER_IDS[DRV_COUNT + 1];   /* NULL-terminated */
extern const char *const DRIVER_NAMES[DRV_COUNT];

int mode_index(const char *id);     /* -1 if unknown */
int effect_index(const char *id);
int driver_index(const char *id);
int param_index(int mode, const char *key);

#endif
