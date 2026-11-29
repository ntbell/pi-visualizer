/* Settings: the in-memory struct, JSON load/save, validation, and a
 * thread-safe store shared by the dashboard (writer) and renderer (reader). */
#ifndef VIS_CONFIG_H
#define VIS_CONFIG_H

#include <pthread.h>
#include <stdint.h>

#include "audio/dsp.h"
#include "config/schema.h"
#include "render/palette.h"

#define MAX_CUSTOM_PALETTES 8
#define MEDIA_ID_MAX        40
#define MAX_SLIDESHOW       64

enum { PCYCLE_OFF, PCYCLE_TIME, PCYCLE_BEAT };
enum { OVL_TOP_LEFT, OVL_TOP_RIGHT, OVL_BOTTOM_LEFT, OVL_BOTTOM_RIGHT, OVL_BOTTOM_CENTER };

typedef struct {
    int enabled;
    float strength;     /* 0..1 */
    int driver;         /* DRV_* */
} fx_setting;

typedef struct {
    struct {
        int width, height, refresh_hz;
        char connector[24];
        int rotation;           /* 0, 90, 180, 270 */
        int flip_x, flip_y;
        float area[4];          /* x, y (from top-left), w, h as fractions of the screen */
        int fps;                /* 30 or 60 */
        float brightness;       /* 0..1 overall dimmer */
        int test_pattern;       /* framing grid instead of the mode */
        float render_scale[MODE_COUNT];   /* 1 = native; lower renders smaller and scales up (PLAN.md §9) */
    } display;
    struct {
        char device[64];        /* "auto" or an ALSA device name */
        int channel;            /* 0 = left, 1 = right slot of the I2S frame */
        int bands;
        float gain_db;          /* added to the signal before analysis */
        float noise_floor_db;
        float attack_ms, release_ms;
        float range_db;
        float band_agc;
    } audio;
    int mode;                   /* MODE_* */
    float mode_params[MODE_COUNT][MAX_MODE_PARAMS];
    struct {
        char name[PALETTE_NAME_MAX];
        int cycle;              /* PCYCLE_* */
        float cycle_s;
        palette custom[MAX_CUSTOM_PALETTES];
        int ncustom;
    } palette;
    fx_setting fx[FX_COUNT];
    struct {
        char video[MEDIA_ID_MAX];
        char image[MEDIA_ID_MAX];
        char slideshow[MAX_SLIDESHOW][MEDIA_ID_MAX];
        int nslideshow;
    } media;
    struct {
        int enabled;
        float area[4];          /* x, y (from top-left), w, h as fractions of the mode's area */
    } protect;                  /* distorting effects stay out of this rectangle (faces) */
    struct {
        int clock, clock_24h;
        char text[96];
        int position;           /* OVL_* */
        float scale;            /* text height as a fraction of screen height */
    } overlay;
    struct {
        int dim_when_silent;
        float after_s;
    } idle;
} vis_config;

void config_defaults(vis_config *c);

/* Apply a (partial) JSON object. Unknown keys are ignored; out-of-range numbers
 * are clamped; invalid names (mode, palette, driver...) are errors. On error
 * nothing is changed, *err points to a static message, and -1 is returned. */
struct cJSON;
int  config_apply_json(vis_config *c, const struct cJSON *j, const char **err);
struct cJSON *config_to_json(const vis_config *c);

int  config_load(vis_config *c, const char *path);        /* missing file = defaults, 0 */
int  config_save(const vis_config *c, const char *path);  /* atomic: temp + rename */

/* Palette lookup across built-ins and custom palettes. */
const palette *config_find_palette(const vis_config *c, const char *name);

/* Analysis settings derived from the audio section. */
dsp_config config_dsp(const vis_config *c, int sample_rate);

/* Media ids are server-generated: [a-z0-9-] only, so they are safe in paths. */
int  media_id_valid(const char *id);

/* --- thread-safe store --- */
typedef struct {
    pthread_mutex_t lock;
    vis_config cfg;
    uint64_t version;           /* bumps on every change */
    char path[512];
} config_store;

int      store_init(config_store *s, const char *path);
void     store_get(config_store *s, vis_config *out, uint64_t *version);
uint64_t store_version(config_store *s);
/* Validate + apply + save. Returns 0 or -1 with *err set. */
int      store_patch(config_store *s, const struct cJSON *patch, const char **err);
/* Arbitrary edit under the lock (e.g. removing a deleted media id); saves after. */
void     store_edit(config_store *s, void (*fn)(vis_config *, void *), void *arg);

#endif
