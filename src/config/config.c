#include "config/config.h"

#include <ctype.h>
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cJSON.h"

static const char *const PCYCLE_IDS[] = { "off", "time", "beat", NULL };
static const char *const OVL_IDS[] = { "top_left", "top_right", "bottom_left", "bottom_right", "bottom_center", NULL };
static const char *const CHANNEL_IDS[] = { "left", "right", NULL };

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void config_defaults(vis_config *c)
{
    memset(c, 0, sizeof *c);
    c->display.width = 1920;
    c->display.height = 1080;
    c->display.refresh_hz = 60;
    snprintf(c->display.connector, sizeof c->display.connector, "HDMI-A-1");
    c->display.area[2] = c->display.area[3] = 1.0f;
    c->display.fps = 60;
    c->display.brightness = 1.0f;
    for (int m = 0; m < MODE_COUNT; m++)
        c->display.render_scale[m] = 1.0f;

    snprintf(c->audio.device, sizeof c->audio.device, "auto");
    dsp_config d = dsp_config_default();
    c->audio.bands = d.num_bands;
    c->audio.gain_db = 0;
    c->audio.noise_floor_db = d.noise_floor_db;
    c->audio.attack_ms = d.attack_s * 1000.0f;
    c->audio.release_ms = d.release_s * 1000.0f;
    c->audio.range_db = d.range_db;
    c->audio.band_agc = d.band_agc;

    c->mode = MODE_BARS;
    for (int m = 0; m < MODE_COUNT; m++)
        for (int p = 0; p < MODES[m].nparams; p++)
            c->mode_params[m][p] = MODES[m].params[p].def;

    snprintf(c->palette.name, sizeof c->palette.name, "Neon");
    c->palette.cycle = PCYCLE_OFF;
    c->palette.cycle_s = 30;

    for (int f = 0; f < FX_COUNT; f++) {
        c->fx[f].enabled = EFFECTS[f].default_enabled;
        c->fx[f].strength = EFFECTS[f].default_strength;
        c->fx[f].driver = EFFECTS[f].default_driver;
    }

    c->protect.enabled = 0;
    c->protect.area[0] = 0.3f;
    c->protect.area[1] = 0.15f;
    c->protect.area[2] = 0.4f;
    c->protect.area[3] = 0.6f;

    c->overlay.clock_24h = 0;
    c->overlay.position = OVL_BOTTOM_RIGHT;
    c->overlay.scale = 0.06f;
    c->idle.dim_when_silent = 1;
    c->idle.after_s = 120;
}

const palette *config_find_palette(const vis_config *c, const char *name)
{
    for (int i = 0; i < c->palette.ncustom; i++)
        if (strcmp(c->palette.custom[i].name, name) == 0)
            return &c->palette.custom[i];
    for (int i = 0; i < palette_builtin_count(); i++)
        if (strcmp(palette_builtin(i)->name, name) == 0)
            return palette_builtin(i);
    return NULL;
}

dsp_config config_dsp(const vis_config *c, int sample_rate)
{
    dsp_config d = dsp_config_default();
    d.sample_rate = sample_rate;
    d.num_bands = c->audio.bands;
    d.gain_db = c->audio.gain_db;
    d.noise_floor_db = c->audio.noise_floor_db;
    d.attack_s = c->audio.attack_ms / 1000.0f;
    d.release_s = c->audio.release_ms / 1000.0f;
    d.range_db = c->audio.range_db;
    d.band_agc = c->audio.band_agc;
    return d;
}

int media_id_valid(const char *id)
{
    size_t n = strlen(id);
    if (n == 0 || n >= MEDIA_ID_MAX)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!(islower((unsigned char)id[i]) || isdigit((unsigned char)id[i]) || id[i] == '-'))
            return 0;
    return 1;
}

/* ---------------------------------------------------------------- parsing -- */

typedef struct { const char *err; } jctx;

#define FAIL(ctx, msg) do { (ctx)->err = (msg); return -1; } while (0)

static int j_num(jctx *x, const cJSON *o, const char *k, float *dst, float lo, float hi)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    if (!v) return 0;
    if (!cJSON_IsNumber(v) || !isfinite(v->valuedouble)) FAIL(x, "expected a number");
    *dst = clampf((float)v->valuedouble, lo, hi);
    return 0;
}

static int j_int(jctx *x, const cJSON *o, const char *k, int *dst, int lo, int hi)
{
    float f = (float)*dst;
    if (j_num(x, o, k, &f, (float)lo, (float)hi)) return -1;
    *dst = (int)lrintf(f);
    return 0;
}

static int j_bool(jctx *x, const cJSON *o, const char *k, int *dst)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    if (!v) return 0;
    if (cJSON_IsBool(v)) *dst = cJSON_IsTrue(v);
    else if (cJSON_IsNumber(v)) *dst = v->valuedouble != 0;
    else FAIL(x, "expected true or false");
    return 0;
}

static int j_str(jctx *x, const cJSON *o, const char *k, char *dst, size_t size)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    if (!v) return 0;
    if (!cJSON_IsString(v)) FAIL(x, "expected a string");
    if (strlen(v->valuestring) >= size) FAIL(x, "string too long");
    snprintf(dst, size, "%s", v->valuestring);
    return 0;
}

/* An enum accepts its option name or its index. */
static int j_enum(jctx *x, const cJSON *o, const char *k, int *dst, const char *const *opts)
{
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    if (!v) return 0;
    int n = 0;
    while (opts[n]) n++;
    if (cJSON_IsString(v)) {
        for (int i = 0; i < n; i++)
            if (strcmp(opts[i], v->valuestring) == 0) { *dst = i; return 0; }
        FAIL(x, "unknown option");
    }
    if (cJSON_IsNumber(v) && v->valuedouble >= 0 && v->valuedouble < n) {
        *dst = (int)v->valuedouble;
        return 0;
    }
    FAIL(x, "unknown option");
}

static int parse_color(const char *s, uint32_t *out)
{
    if (s[0] != '#' || strlen(s) != 7) return -1;
    for (int i = 1; i < 7; i++)
        if (!isxdigit((unsigned char)s[i])) return -1;
    *out = (uint32_t)strtoul(s + 1, NULL, 16);
    return 0;
}

static int apply_display(jctx *x, vis_config *c, const cJSON *o)
{
    if (j_int(x, o, "width", &c->display.width, 64, 4096) ||
        j_int(x, o, "height", &c->display.height, 64, 4096) ||
        j_int(x, o, "refresh_hz", &c->display.refresh_hz, 24, 240) ||
        j_str(x, o, "connector", c->display.connector, sizeof c->display.connector) ||
        j_bool(x, o, "flip_x", &c->display.flip_x) ||
        j_bool(x, o, "flip_y", &c->display.flip_y) ||
        j_bool(x, o, "test_pattern", &c->display.test_pattern) ||
        j_num(x, o, "brightness", &c->display.brightness, 0.05f, 1))
        return -1;
    const cJSON *r = cJSON_GetObjectItemCaseSensitive(o, "rotation");
    if (r) {
        if (!cJSON_IsNumber(r)) FAIL(x, "rotation must be 0, 90, 180 or 270");
        int deg = (int)r->valuedouble;
        if (deg != 0 && deg != 90 && deg != 180 && deg != 270)
            FAIL(x, "rotation must be 0, 90, 180 or 270");
        c->display.rotation = deg;
    }
    const cJSON *f = cJSON_GetObjectItemCaseSensitive(o, "fps");
    if (f) {
        if (!cJSON_IsNumber(f) || (f->valuedouble != 30 && f->valuedouble != 60))
            FAIL(x, "fps must be 30 or 60");
        c->display.fps = (int)f->valuedouble;
    }
    const cJSON *rs = cJSON_GetObjectItemCaseSensitive(o, "render_scale");
    if (rs) {
        if (!cJSON_IsObject(rs)) FAIL(x, "render_scale must map mode names to 0.4..1");
        const cJSON *e;
        cJSON_ArrayForEach(e, rs) {
            int mi = mode_index(e->string);
            if (mi < 0) continue;
            if (!cJSON_IsNumber(e)) FAIL(x, "render_scale values must be numbers");
            c->display.render_scale[mi] = clampf((float)e->valuedouble, 0.4f, 1.0f);
        }
    }
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(o, "area");
    if (a) {
        if (!cJSON_IsArray(a) || cJSON_GetArraySize(a) != 4) FAIL(x, "area must be [x, y, w, h]");
        float v[4];
        for (int i = 0; i < 4; i++) {
            const cJSON *e = cJSON_GetArrayItem(a, i);
            if (!cJSON_IsNumber(e)) FAIL(x, "area must be [x, y, w, h]");
            v[i] = clampf((float)e->valuedouble, 0, 1);
        }
        v[2] = clampf(v[2], 0.05f, 1 - v[0]);
        v[3] = clampf(v[3], 0.05f, 1 - v[1]);
        if (v[0] > 0.95f || v[1] > 0.95f) FAIL(x, "area is off screen");
        memcpy(c->display.area, v, sizeof v);
    }
    return 0;
}

static int apply_audio(jctx *x, vis_config *c, const cJSON *o)
{
    return j_str(x, o, "device", c->audio.device, sizeof c->audio.device) ||
           j_enum(x, o, "channel", &c->audio.channel, CHANNEL_IDS) ||
           j_int(x, o, "bands", &c->audio.bands, 8, VIS_MAX_BANDS) ||
           j_num(x, o, "gain_db", &c->audio.gain_db, -20, 40) ||
           j_num(x, o, "noise_floor_db", &c->audio.noise_floor_db, -100, -20) ||
           j_num(x, o, "attack_ms", &c->audio.attack_ms, 1, 200) ||
           j_num(x, o, "release_ms", &c->audio.release_ms, 10, 2000) ||
           j_num(x, o, "range_db", &c->audio.range_db, 20, 80) ||
           j_num(x, o, "band_agc", &c->audio.band_agc, 0, 1) ? -1 : 0;
}

static int apply_mode_params(jctx *x, vis_config *c, const cJSON *modes)
{
    const cJSON *m;
    cJSON_ArrayForEach(m, modes) {
        int mi = mode_index(m->string);
        if (mi < 0 || !cJSON_IsObject(m)) continue;
        for (int p = 0; p < MODES[mi].nparams; p++) {
            const param_def *pd = &MODES[mi].params[p];
            float *dst = &c->mode_params[mi][p];
            int iv = (int)*dst;
            switch (pd->type) {
            case P_FLOAT:
                if (j_num(x, m, pd->key, dst, pd->min, pd->max)) return -1;
                break;
            case P_INT:
                if (j_int(x, m, pd->key, &iv, (int)pd->min, (int)pd->max)) return -1;
                *dst = (float)iv;
                break;
            case P_BOOL:
                if (j_bool(x, m, pd->key, &iv)) return -1;
                *dst = (float)iv;
                break;
            case P_ENUM:
                if (j_enum(x, m, pd->key, &iv, pd->options)) return -1;
                *dst = (float)iv;
                break;
            }
        }
    }
    return 0;
}

static int apply_palette(jctx *x, vis_config *c, const cJSON *o)
{
    if (j_enum(x, o, "cycle", &c->palette.cycle, PCYCLE_IDS) ||
        j_num(x, o, "cycle_s", &c->palette.cycle_s, 2, 600))
        return -1;
    const cJSON *custom = cJSON_GetObjectItemCaseSensitive(o, "custom");
    if (custom) {
        if (!cJSON_IsArray(custom)) FAIL(x, "custom palettes must be a list");
        if (cJSON_GetArraySize(custom) > MAX_CUSTOM_PALETTES) FAIL(x, "too many custom palettes");
        palette list[MAX_CUSTOM_PALETTES];
        int n = 0;
        const cJSON *p;
        cJSON_ArrayForEach(p, custom) {
            palette *dst = &list[n];
            memset(dst, 0, sizeof *dst);
            const cJSON *name = cJSON_GetObjectItemCaseSensitive(p, "name");
            const cJSON *stops = cJSON_GetObjectItemCaseSensitive(p, "stops");
            if (!cJSON_IsString(name) || !name->valuestring[0] || strlen(name->valuestring) >= PALETTE_NAME_MAX)
                FAIL(x, "custom palette needs a name");
            for (int b = 0; b < palette_builtin_count(); b++)
                if (strcmp(palette_builtin(b)->name, name->valuestring) == 0)
                    FAIL(x, "custom palette name clashes with a built-in one");
            for (int k = 0; k < n; k++)
                if (strcmp(list[k].name, name->valuestring) == 0)
                    FAIL(x, "duplicate custom palette name");
            snprintf(dst->name, sizeof dst->name, "%s", name->valuestring);
            if (!cJSON_IsArray(stops)) FAIL(x, "custom palette needs stops");
            int ns = cJSON_GetArraySize(stops);
            if (ns < 2 || ns > PALETTE_MAX_STOPS) FAIL(x, "a palette needs 2 to 8 colors");
            const cJSON *s;
            cJSON_ArrayForEach(s, stops) {
                if (!cJSON_IsString(s) || parse_color(s->valuestring, &dst->stops[dst->count]))
                    FAIL(x, "colors must look like #rrggbb");
                dst->count++;
            }
            n++;
        }
        memcpy(c->palette.custom, list, sizeof list);
        c->palette.ncustom = n;
    }
    char name[PALETTE_NAME_MAX];
    snprintf(name, sizeof name, "%s", c->palette.name);
    if (j_str(x, o, "name", name, sizeof name)) return -1;
    if (!config_find_palette(c, name)) FAIL(x, "unknown palette");
    snprintf(c->palette.name, sizeof c->palette.name, "%s", name);
    return 0;
}

static int apply_effects(jctx *x, vis_config *c, const cJSON *o)
{
    const cJSON *e;
    cJSON_ArrayForEach(e, o) {
        int fi = effect_index(e->string);
        if (fi < 0 || !cJSON_IsObject(e)) continue;
        if (j_bool(x, e, "enabled", &c->fx[fi].enabled) ||
            j_num(x, e, "strength", &c->fx[fi].strength, 0, 1) ||
            j_enum(x, e, "driver", &c->fx[fi].driver, DRIVER_IDS))
            return -1;
    }
    return 0;
}

static int j_media_id(jctx *x, const cJSON *o, const char *k, char *dst)
{
    char tmp[MEDIA_ID_MAX];
    tmp[0] = 0;
    const cJSON *v = cJSON_GetObjectItemCaseSensitive(o, k);
    if (!v) return 0;
    if (cJSON_IsNull(v)) { dst[0] = 0; return 0; }
    if (j_str(x, o, k, tmp, sizeof tmp)) return -1;
    if (tmp[0] && !media_id_valid(tmp)) FAIL(x, "invalid media id");
    snprintf(dst, MEDIA_ID_MAX, "%s", tmp);
    return 0;
}

static int apply_media(jctx *x, vis_config *c, const cJSON *o)
{
    if (j_media_id(x, o, "video", c->media.video) || j_media_id(x, o, "image", c->media.image))
        return -1;
    const cJSON *s = cJSON_GetObjectItemCaseSensitive(o, "slideshow");
    if (s) {
        if (!cJSON_IsArray(s) || cJSON_GetArraySize(s) > MAX_SLIDESHOW) FAIL(x, "slideshow must be a list of up to 64 ids");
        int n = 0;
        const cJSON *e;
        char ids[MAX_SLIDESHOW][MEDIA_ID_MAX];
        cJSON_ArrayForEach(e, s) {
            if (!cJSON_IsString(e) || !media_id_valid(e->valuestring)) FAIL(x, "invalid media id");
            snprintf(ids[n++], MEDIA_ID_MAX, "%s", e->valuestring);
        }
        memcpy(c->media.slideshow, ids, sizeof ids);
        c->media.nslideshow = n;
    }
    return 0;
}

static int apply_overlay(jctx *x, vis_config *c, const cJSON *o)
{
    if (j_bool(x, o, "clock", &c->overlay.clock) ||
        j_bool(x, o, "clock_24h", &c->overlay.clock_24h) ||
        j_str(x, o, "text", c->overlay.text, sizeof c->overlay.text) ||
        j_enum(x, o, "position", &c->overlay.position, OVL_IDS) ||
        j_num(x, o, "scale", &c->overlay.scale, 0.02f, 0.3f))
        return -1;
    for (char *p = c->overlay.text; *p; p++)       /* the bitmap font is ASCII only */
        if ((unsigned char)*p < 32 || (unsigned char)*p > 126) *p = '?';
    return 0;
}

static int parse_rect(jctx *x, const cJSON *a, float out[4], float min_size)
{
    if (!cJSON_IsArray(a) || cJSON_GetArraySize(a) != 4) FAIL(x, "area must be [x, y, w, h]");
    float v[4];
    for (int i = 0; i < 4; i++) {
        const cJSON *e = cJSON_GetArrayItem(a, i);
        if (!cJSON_IsNumber(e)) FAIL(x, "area must be [x, y, w, h]");
        v[i] = clampf((float)e->valuedouble, 0, 1);
    }
    if (v[0] > 1 - min_size || v[1] > 1 - min_size) FAIL(x, "area is off screen");
    v[2] = clampf(v[2], min_size, 1 - v[0]);
    v[3] = clampf(v[3], min_size, 1 - v[1]);
    memcpy(out, v, sizeof v);
    return 0;
}

static int apply_protect(jctx *x, vis_config *c, const cJSON *o)
{
    if (j_bool(x, o, "enabled", &c->protect.enabled)) return -1;
    const cJSON *a = cJSON_GetObjectItemCaseSensitive(o, "area");
    return a ? parse_rect(x, a, c->protect.area, 0.02f) : 0;
}

int config_apply_json(vis_config *c, const cJSON *j, const char **err)
{
    static const char *bad = "settings must be a JSON object";
    if (!cJSON_IsObject(j)) { *err = bad; return -1; }

    vis_config n = *c;
    jctx x = { NULL };
    const cJSON *o;
    const char *where = "";

#define SECTION(key, fn) \
    if ((o = cJSON_GetObjectItemCaseSensitive(j, key))) { \
        where = key; \
        if (!cJSON_IsObject(o)) { x.err = "expected an object"; goto fail; } \
        if (fn(&x, &n, o)) goto fail; \
    }
    SECTION("display", apply_display)
    SECTION("audio", apply_audio)
    SECTION("modes", apply_mode_params)
    SECTION("palette", apply_palette)
    SECTION("effects", apply_effects)
    SECTION("media", apply_media)
    SECTION("overlay", apply_overlay)
    SECTION("protect", apply_protect)
#undef SECTION
    if ((o = cJSON_GetObjectItemCaseSensitive(j, "idle"))) {
        where = "idle";
        if (j_bool(&x, o, "dim_when_silent", &n.idle.dim_when_silent) ||
            j_num(&x, o, "after_s", &n.idle.after_s, 5, 3600))
            goto fail;
    }
    if ((o = cJSON_GetObjectItemCaseSensitive(j, "mode"))) {
        where = "mode";
        int mi = cJSON_IsString(o) ? mode_index(o->valuestring) : -1;
        if (mi < 0) { x.err = "unknown mode"; goto fail; }
        n.mode = mi;
    }
    *c = n;
    return 0;

fail: {
        static char msg[160];
        snprintf(msg, sizeof msg, "%s: %s", where, x.err ? x.err : "invalid value");
        *err = msg;
        return -1;
    }
}

/* ------------------------------------------------------------- serializing -- */

static void add_color(cJSON *arr, uint32_t rgb)
{
    char s[8];
    snprintf(s, sizeof s, "#%06x", rgb & 0xffffff);
    cJSON_AddItemToArray(arr, cJSON_CreateString(s));
}

cJSON *config_to_json(const vis_config *c)
{
    cJSON *j = cJSON_CreateObject();

    cJSON *d = cJSON_AddObjectToObject(j, "display");
    cJSON_AddNumberToObject(d, "width", c->display.width);
    cJSON_AddNumberToObject(d, "height", c->display.height);
    cJSON_AddNumberToObject(d, "refresh_hz", c->display.refresh_hz);
    cJSON_AddStringToObject(d, "connector", c->display.connector);
    cJSON_AddNumberToObject(d, "rotation", c->display.rotation);
    cJSON_AddBoolToObject(d, "flip_x", c->display.flip_x);
    cJSON_AddBoolToObject(d, "flip_y", c->display.flip_y);
    cJSON *area = cJSON_AddArrayToObject(d, "area");
    for (int i = 0; i < 4; i++)
        cJSON_AddItemToArray(area, cJSON_CreateNumber(roundf(c->display.area[i] * 1000) / 1000));
    cJSON_AddNumberToObject(d, "fps", c->display.fps);
    cJSON_AddNumberToObject(d, "brightness", c->display.brightness);
    cJSON_AddBoolToObject(d, "test_pattern", c->display.test_pattern);
    cJSON *rsj = cJSON_AddObjectToObject(d, "render_scale");
    for (int m = 0; m < MODE_COUNT; m++)
        cJSON_AddNumberToObject(rsj, MODES[m].id, roundf(c->display.render_scale[m] * 1000) / 1000);

    cJSON *a = cJSON_AddObjectToObject(j, "audio");
    cJSON_AddStringToObject(a, "device", c->audio.device);
    cJSON_AddStringToObject(a, "channel", CHANNEL_IDS[c->audio.channel]);
    cJSON_AddNumberToObject(a, "bands", c->audio.bands);
    cJSON_AddNumberToObject(a, "gain_db", c->audio.gain_db);
    cJSON_AddNumberToObject(a, "noise_floor_db", c->audio.noise_floor_db);
    cJSON_AddNumberToObject(a, "attack_ms", c->audio.attack_ms);
    cJSON_AddNumberToObject(a, "release_ms", c->audio.release_ms);
    cJSON_AddNumberToObject(a, "range_db", c->audio.range_db);
    cJSON_AddNumberToObject(a, "band_agc", c->audio.band_agc);

    cJSON_AddStringToObject(j, "mode", MODES[c->mode].id);
    cJSON *modes = cJSON_AddObjectToObject(j, "modes");
    for (int m = 0; m < MODE_COUNT; m++) {
        cJSON *mo = cJSON_AddObjectToObject(modes, MODES[m].id);
        for (int p = 0; p < MODES[m].nparams; p++) {
            const param_def *pd = &MODES[m].params[p];
            float v = c->mode_params[m][p];
            switch (pd->type) {
            case P_FLOAT: cJSON_AddNumberToObject(mo, pd->key, roundf(v * 1000) / 1000); break;
            case P_INT:   cJSON_AddNumberToObject(mo, pd->key, (int)v); break;
            case P_BOOL:  cJSON_AddBoolToObject(mo, pd->key, v != 0); break;
            case P_ENUM:  cJSON_AddStringToObject(mo, pd->key, pd->options[(int)v]); break;
            }
        }
    }

    cJSON *p = cJSON_AddObjectToObject(j, "palette");
    cJSON_AddStringToObject(p, "name", c->palette.name);
    cJSON_AddStringToObject(p, "cycle", PCYCLE_IDS[c->palette.cycle]);
    cJSON_AddNumberToObject(p, "cycle_s", c->palette.cycle_s);
    cJSON *custom = cJSON_AddArrayToObject(p, "custom");
    for (int i = 0; i < c->palette.ncustom; i++) {
        cJSON *cp = cJSON_CreateObject();
        cJSON_AddStringToObject(cp, "name", c->palette.custom[i].name);
        cJSON *stops = cJSON_AddArrayToObject(cp, "stops");
        for (int s = 0; s < c->palette.custom[i].count; s++)
            add_color(stops, c->palette.custom[i].stops[s]);
        cJSON_AddItemToArray(custom, cp);
    }

    cJSON *fx = cJSON_AddObjectToObject(j, "effects");
    for (int f = 0; f < FX_COUNT; f++) {
        cJSON *e = cJSON_AddObjectToObject(fx, EFFECTS[f].id);
        cJSON_AddBoolToObject(e, "enabled", c->fx[f].enabled);
        cJSON_AddNumberToObject(e, "strength", roundf(c->fx[f].strength * 1000) / 1000);
        cJSON_AddStringToObject(e, "driver", DRIVER_IDS[c->fx[f].driver]);
    }

    cJSON *md = cJSON_AddObjectToObject(j, "media");
    cJSON_AddStringToObject(md, "video", c->media.video);
    cJSON_AddStringToObject(md, "image", c->media.image);
    cJSON *ss = cJSON_AddArrayToObject(md, "slideshow");
    for (int i = 0; i < c->media.nslideshow; i++)
        cJSON_AddItemToArray(ss, cJSON_CreateString(c->media.slideshow[i]));

    cJSON *pr = cJSON_AddObjectToObject(j, "protect");
    cJSON_AddBoolToObject(pr, "enabled", c->protect.enabled);
    cJSON *pa = cJSON_AddArrayToObject(pr, "area");
    for (int i = 0; i < 4; i++)
        cJSON_AddItemToArray(pa, cJSON_CreateNumber(roundf(c->protect.area[i] * 1000) / 1000));

    cJSON *ov = cJSON_AddObjectToObject(j, "overlay");
    cJSON_AddBoolToObject(ov, "clock", c->overlay.clock);
    cJSON_AddBoolToObject(ov, "clock_24h", c->overlay.clock_24h);
    cJSON_AddStringToObject(ov, "text", c->overlay.text);
    cJSON_AddStringToObject(ov, "position", OVL_IDS[c->overlay.position]);
    cJSON_AddNumberToObject(ov, "scale", roundf(c->overlay.scale * 1000) / 1000);

    cJSON *idle = cJSON_AddObjectToObject(j, "idle");
    cJSON_AddBoolToObject(idle, "dim_when_silent", c->idle.dim_when_silent);
    cJSON_AddNumberToObject(idle, "after_s", c->idle.after_s);
    return j;
}

/* -------------------------------------------------------------------- files -- */

int config_load(vis_config *c, const char *path)
{
    config_defaults(c);
    FILE *f = fopen(path, "rb");
    if (!f)
        return 0;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > (1 << 20)) {
        fclose(f);
        fprintf(stderr, "config: %s is too large, using defaults\n", path);
        return -1;
    }
    char *buf = malloc((size_t)n + 1);
    size_t got = buf ? fread(buf, 1, (size_t)n, f) : 0;
    fclose(f);
    if (!buf || got != (size_t)n) {
        free(buf);
        return -1;
    }
    buf[n] = 0;
    cJSON *j = cJSON_Parse(buf);
    free(buf);
    if (!j) {
        fprintf(stderr, "config: %s is not valid JSON, using defaults\n", path);
        return -1;
    }
    const char *err = NULL;
    int rc = config_apply_json(c, j, &err);
    cJSON_Delete(j);
    if (rc) {
        fprintf(stderr, "config: %s: %s; using defaults\n", path, err);
        config_defaults(c);
        return -1;
    }
    return 0;
}

int config_save(const vis_config *c, const char *path)
{
    cJSON *j = config_to_json(c);
    char *text = cJSON_Print(j);
    cJSON_Delete(j);
    if (!text) return -1;

    char tmp[600];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        free(text);
        return -1;
    }
    size_t len = strlen(text);
    int ok = write(fd, text, len) == (ssize_t)len && write(fd, "\n", 1) == 1 && fsync(fd) == 0;
    close(fd);
    free(text);
    if (!ok || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* -------------------------------------------------------------------- store -- */

int store_init(config_store *s, const char *path)
{
    pthread_mutex_init(&s->lock, NULL);
    snprintf(s->path, sizeof s->path, "%s", path);
    s->version = 1;
    return config_load(&s->cfg, path);
}

void store_get(config_store *s, vis_config *out, uint64_t *version)
{
    pthread_mutex_lock(&s->lock);
    *out = s->cfg;
    if (version) *version = s->version;
    pthread_mutex_unlock(&s->lock);
}

uint64_t store_version(config_store *s)
{
    pthread_mutex_lock(&s->lock);
    uint64_t v = s->version;
    pthread_mutex_unlock(&s->lock);
    return v;
}

int store_patch(config_store *s, const cJSON *patch, const char **err)
{
    pthread_mutex_lock(&s->lock);
    int rc = config_apply_json(&s->cfg, patch, err);
    if (rc == 0) {
        s->version++;
        if (config_save(&s->cfg, s->path) != 0)
            fprintf(stderr, "config: could not save %s\n", s->path);
    }
    pthread_mutex_unlock(&s->lock);
    return rc;
}

void store_edit(config_store *s, void (*fn)(vis_config *, void *), void *arg)
{
    pthread_mutex_lock(&s->lock);
    fn(&s->cfg, arg);
    s->version++;
    if (config_save(&s->cfg, s->path) != 0)
        fprintf(stderr, "config: could not save %s\n", s->path);
    pthread_mutex_unlock(&s->lock);
}
