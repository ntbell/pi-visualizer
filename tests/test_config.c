#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "cJSON.h"
#include "config/config.h"
#include "test.h"

static int patch(vis_config *c, const char *json, const char **err)
{
    cJSON *j = cJSON_Parse(json);
    if (!j) { *err = "test JSON did not parse"; return -2; }
    int rc = config_apply_json(c, j, err);
    cJSON_Delete(j);
    return rc;
}

static void test_defaults_valid(void)
{
    vis_config c;
    config_defaults(&c);
    CHECK(c.display.width == 1920 && c.display.height == 1080, "1080p default");
    CHECK(c.mode == MODE_BARS, "bars default");
    CHECK(config_find_palette(&c, c.palette.name) != NULL, "default palette exists");
    for (int m = 0; m < MODE_COUNT; m++) {
        CHECK(MODES[m].nparams <= MAX_MODE_PARAMS, "%s has too many params", MODES[m].id);
        for (int p = 0; p < MODES[m].nparams; p++) {
            const param_def *pd = &MODES[m].params[p];
            CHECK(pd->def >= pd->min && pd->def <= pd->max, "%s.%s default in range", MODES[m].id, pd->key);
            if (pd->type == P_ENUM) {
                int n = 0;
                while (pd->options[n]) n++;
                CHECK((int)pd->max == n - 1, "%s.%s enum max matches options", MODES[m].id, pd->key);
            }
        }
    }
}

static void test_roundtrip(void)
{
    vis_config a, b;
    config_defaults(&a);
    const char *err = NULL;
    int rc = patch(&a, "{\"mode\":\"tunnel\",\"display\":{\"rotation\":90,\"area\":[0.1,0.2,0.5,0.5]},"
                       "\"modes\":{\"bars\":{\"style\":\"mirrored\",\"gap\":0.4}},"
                       "\"palette\":{\"custom\":[{\"name\":\"Mine\",\"stops\":[\"#ff0000\",\"#00ff00\"]}],\"name\":\"Mine\"},"
                       "\"effects\":{\"glitch\":{\"enabled\":true,\"driver\":\"treble_beat\"}},"
                       "\"media\":{\"slideshow\":[\"a1\",\"b2\"]},\"overlay\":{\"clock\":true,\"text\":\"hi\"}}", &err);
    CHECK(rc == 0, "patch ok (%s)", err ? err : "");

    cJSON *j = config_to_json(&a);
    config_defaults(&b);
    rc = config_apply_json(&b, j, &err);
    cJSON_Delete(j);
    CHECK(rc == 0, "reapply ok (%s)", err ? err : "");
    CHECK(b.mode == MODE_TUNNEL, "mode");
    CHECK(b.display.rotation == 90, "rotation");
    CHECK(b.display.area[1] > 0.199f && b.display.area[1] < 0.201f, "area");
    CHECK(b.mode_params[MODE_BARS][param_index(MODE_BARS, "style")] == 1, "enum param");
    CHECK(strcmp(b.palette.name, "Mine") == 0 && b.palette.ncustom == 1, "custom palette");
    CHECK(b.palette.custom[0].stops[1] == 0x00ff00, "palette color");
    CHECK(b.fx[FX_GLITCH].enabled && b.fx[FX_GLITCH].driver == DRV_TREBLE_BEAT, "effect");
    CHECK(b.media.nslideshow == 2 && strcmp(b.media.slideshow[1], "b2") == 0, "slideshow");
    CHECK(b.overlay.clock && strcmp(b.overlay.text, "hi") == 0, "overlay");
}

static void test_validation(void)
{
    vis_config c, before;
    config_defaults(&c);
    const char *err = NULL;

    before = c;
    CHECK(patch(&c, "{\"mode\":\"nope\"}", &err) == -1, "unknown mode rejected");
    CHECK(memcmp(&c, &before, sizeof c) == 0, "rejected patch changes nothing");

    CHECK(patch(&c, "{\"display\":{\"rotation\":45}}", &err) == -1, "bad rotation");
    CHECK(patch(&c, "{\"display\":{\"fps\":50}}", &err) == -1, "bad fps");
    CHECK(patch(&c, "{\"palette\":{\"name\":\"Nope\"}}", &err) == -1, "unknown palette");
    CHECK(patch(&c, "{\"palette\":{\"custom\":[{\"name\":\"Neon\",\"stops\":[\"#000000\",\"#ffffff\"]}]}}", &err) == -1,
          "custom name clashing with built-in");
    CHECK(patch(&c, "{\"palette\":{\"custom\":[{\"name\":\"X\",\"stops\":[\"red\",\"#ffffff\"]}]}}", &err) == -1, "bad color");
    CHECK(patch(&c, "{\"media\":{\"video\":\"../etc/passwd\"}}", &err) == -1, "path traversal id rejected");
    CHECK(patch(&c, "{\"effects\":{\"zoom\":{\"driver\":\"wobble\"}}}", &err) == -1, "unknown driver");
    CHECK(patch(&c, "{\"audio\":{\"bands\":\"many\"}}", &err) == -1, "wrong type");
    CHECK(err && strstr(err, "audio") != NULL, "error names the section (%s)", err ? err : "");

    CHECK(patch(&c, "{\"audio\":{\"bands\":5000},\"modes\":{\"bars\":{\"gap\":-3}},\"whatever\":1}", &err) == 0,
          "out-of-range clamps, unknown keys ignored");
    CHECK(c.audio.bands == VIS_MAX_BANDS, "bands clamped to %d (got %d)", VIS_MAX_BANDS, c.audio.bands);
    CHECK(c.mode_params[MODE_BARS][param_index(MODE_BARS, "gap")] == 0, "gap clamped to 0");

    CHECK(patch(&c, "{\"overlay\":{\"text\":\"caf\\u00e9\"}}", &err) == 0, "non-ASCII text accepted");
    CHECK(strchr(c.overlay.text, '?') != NULL, "non-ASCII replaced (%s)", c.overlay.text);
}

static void test_file(void)
{
    char path[] = "/tmp/vis-test-config-XXXXXX";
    int fd = mkstemp(path);
    close(fd);
    unlink(path);

    vis_config a, b;
    CHECK(config_load(&a, path) == 0, "missing file loads defaults");
    a.mode = MODE_VU;
    CHECK(config_save(&a, path) == 0, "save");
    CHECK(config_load(&b, path) == 0 && b.mode == MODE_VU, "load what was saved");

    FILE *f = fopen(path, "w");
    fputs("{ not json", f);
    fclose(f);
    CHECK(config_load(&b, path) == -1 && b.mode == MODE_BARS, "corrupt file falls back to defaults");
    unlink(path);
}

static void test_presets_and_protect(void)
{
    vis_config c;
    config_defaults(&c);
    for (int i = 0; i < PRESET_COUNT; i++) {
        cJSON *j = cJSON_Parse(PRESETS[i].patch);
        CHECK(j != NULL, "preset %s is valid JSON", PRESETS[i].id);
        const cJSON *fx = cJSON_GetObjectItem(j, "effects");
        for (int f = 0; f < FX_COUNT; f++)
            CHECK(cJSON_GetObjectItem(fx, EFFECTS[f].id) != NULL, "preset %s sets %s", PRESETS[i].id, EFFECTS[f].id);
        const char *err = NULL;
        CHECK(config_apply_json(&c, j, &err) == 0, "preset %s applies (%s)", PRESETS[i].id, err ? err : "");
        cJSON_Delete(j);
    }
    /* Portrait: nothing that distorts is on, and faces are protected. */
    config_defaults(&c);
    cJSON *j = cJSON_Parse(PRESETS[0].patch);
    const char *err = NULL;
    config_apply_json(&c, j, &err);
    cJSON_Delete(j);
    CHECK(strcmp(PRESETS[0].id, "portrait") == 0, "first preset is portrait");
    for (int f = 0; f < FX_COUNT; f++)
        CHECK(!(EFFECTS[f].distorts && c.fx[f].enabled), "portrait leaves %s off", EFFECTS[f].id);
    CHECK(c.protect.enabled, "portrait protects faces");
    CHECK(c.fx[FX_BOKEH].enabled && c.fx[FX_LIGHT_LEAK].enabled && c.fx[FX_FRAME].enabled, "portrait extras on");

    CHECK(patch(&c, "{\"protect\":{\"area\":[0.8,0.1,0.5,0.5]}}", &err) == 0, "protect area accepted");
    CHECK(c.protect.area[0] + c.protect.area[2] <= 1.0001f, "protect width clamped to the screen");
    CHECK(patch(&c, "{\"protect\":{\"area\":[0.1,0.2]}}", &err) == -1, "bad protect area rejected");
    cJSON *out = config_to_json(&c);
    vis_config d;
    config_defaults(&d);
    CHECK(config_apply_json(&d, out, &err) == 0 && d.protect.enabled && fabsf(d.protect.area[0] - 0.8f) < 0.001f,
          "protect round-trips");
    cJSON_Delete(out);
}

static void test_render_scale(void)
{
    vis_config c;
    config_defaults(&c);
    for (int m = 0; m < MODE_COUNT; m++)
        CHECK(c.display.render_scale[m] == 1.0f, "%s renders at full size by default", MODES[m].id);
    const char *err = NULL;
    CHECK(patch(&c, "{\"display\":{\"render_scale\":{\"tunnel\":0.5,\"bars\":0.1,\"nope\":0.5}}}", &err) == 0,
          "render_scale accepted (%s)", err ? err : "");
    CHECK(c.display.render_scale[MODE_TUNNEL] == 0.5f, "tunnel at 50%%");
    CHECK(c.display.render_scale[MODE_BARS] == 0.4f, "too small clamps to 40%%");
    CHECK(c.display.render_scale[MODE_SCOPE] == 1.0f, "other modes untouched");
    CHECK(patch(&c, "{\"display\":{\"render_scale\":{\"tunnel\":\"half\"}}}", &err) == -1, "non-number rejected");
    cJSON *out = config_to_json(&c);
    vis_config d;
    config_defaults(&d);
    CHECK(config_apply_json(&d, out, &err) == 0 && d.display.render_scale[MODE_TUNNEL] == 0.5f, "round-trips");
    cJSON_Delete(out);
}

int main(void)
{
    RUN(test_defaults_valid);
    RUN(test_roundtrip);
    RUN(test_validation);
    RUN(test_file);
    RUN(test_presets_and_protect);
    RUN(test_render_scale);
    return TEST_SUMMARY();
}
