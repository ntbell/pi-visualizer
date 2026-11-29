/* Basic modes: Bars, Oscilloscope, Radial ring, Spectrogram. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "modes/modes.h"
#include "render/ribbon.h"
#include "render/shader.h"
#include "shaders.h"

static GLuint lum_texture(int w, int h, GLint wrap)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    uint8_t *z = calloc((size_t)w * h, 1);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, w, h, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, z);
    free(z);
    return t;
}

/* ------------------------------------------------------------------ bars -- */

typedef struct {
    vis_prog p;
    GLint u_caps, u_style, u_gap, u_height, u_colorby, u_showcaps, u_glow;
    GLuint caps_tex;
    float caps[VIS_MAX_BANDS];
} bars_state;

static int bars_init(void **st, render_ctx *rc)
{
    bars_state *s = calloc(1, sizeof *s);
    if (!s || prog_build(&s->p, "bars", shader_common_vert, shader_bars_frag, NULL)) {
        free(s);
        return -1;
    }
#define U(n) s->n = prog_u(&s->p, #n)
    U(u_caps); U(u_style); U(u_gap); U(u_height); U(u_colorby); U(u_showcaps); U(u_glow);
#undef U
    s->caps_tex = lum_texture(VIS_MAX_BANDS, 1, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, s->caps_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    *st = s;
    return 0;
}

static void bars_draw(void *st, render_ctx *rc)
{
    bars_state *s = st;
    const audio_frame *f = rc->af;
    float fall = rc_param(rc, MODE_BARS, "cap_fall") * rc->dt;
    uint8_t caps[VIS_MAX_BANDS] = { 0 };
    for (int i = 0; i < f->num_bands; i++) {
        s->caps[i] = fmaxf(f->bands[i], s->caps[i] - fall);
        caps[i] = (uint8_t)(fminf(s->caps[i], 1.0f) * 255.0f);
    }
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, s->caps_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, VIS_MAX_BANDS, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE, caps);

    rc_use(rc, &s->p);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, s->caps_tex);
    glUniform1i(s->u_caps, 3);
    glUniform1f(s->u_style, rc_param(rc, MODE_BARS, "style"));
    glUniform1f(s->u_gap, rc_param(rc, MODE_BARS, "gap"));
    glUniform1f(s->u_height, rc_param(rc, MODE_BARS, "height"));
    glUniform1f(s->u_colorby, rc_param(rc, MODE_BARS, "color_by"));
    glUniform1f(s->u_showcaps, rc_param(rc, MODE_BARS, "peak_caps"));
    glUniform1f(s->u_glow, rc_param(rc, MODE_BARS, "glow"));
    quad_draw();
}

static void bars_destroy(void *st)
{
    bars_state *s = st;
    prog_free(&s->p);
    glDeleteTextures(1, &s->caps_tex);
    free(s);
}

/* ----------------------------------------------------------- oscilloscope -- */

typedef struct {
    ribbon rb;
    float pts[VIS_WAVE_LEN * 2];
    float smooth_wave[VIS_WAVE_LEN];
} scope_state;

static int scope_init(void **st, render_ctx *rc)
{
    scope_state *s = calloc(1, sizeof *s);
    if (!s || ribbon_init(&s->rb)) {
        free(s);
        return -1;
    }
    *st = s;
    return 0;
}

static void lut_color(const render_ctx *rc, float t, float out[3])
{
    int i = (int)(fminf(fmaxf(t, 0), 1) * 255.0f);
    for (int c = 0; c < 3; c++)
        out[c] = rc->lut[i * 3 + c] / 255.0f;
}

static void scope_draw(void *st, render_ctx *rc)
{
    scope_state *s = st;
    const audio_frame *f = rc->af;
    float amp = rc_param(rc, MODE_SCOPE, "amplitude");
    float thick = rc_param(rc, MODE_SCOPE, "thickness") *
                  (1.0f + 2.0f * rc_param(rc, MODE_SCOPE, "bass_thickness") * f->group[VIS_GROUP_BASS]);
    float glow = rc_param(rc, MODE_SCOPE, "glow");
    int mirror = rc_param(rc, MODE_SCOPE, "mirror") != 0;

    /* Light smoothing between analysis frames keeps the trace from flickering. */
    float k = 1.0f - expf(-rc->dt / 0.02f);
    for (int i = 0; i < VIS_WAVE_LEN; i++)
        s->smooth_wave[i] += (f->wave[i] - s->smooth_wave[i]) * k;

    float col[3], core[3];
    lut_color(rc, 0.15f + 0.75f * f->centroid, col);
    for (int c = 0; c < 3; c++) core[c] = 0.6f * col[c] + 0.4f;

    for (int pass = 0; pass < (mirror ? 2 : 1); pass++) {
        float sign = pass ? -1.0f : 1.0f;
        for (int i = 0; i < VIS_WAVE_LEN; i++) {
            s->pts[i * 2] = (float)i / (VIS_WAVE_LEN - 1);
            s->pts[i * 2 + 1] = 0.5f + sign * s->smooth_wave[i] * amp * 0.5f;
        }
        float g = glow * (0.25f + 0.75f * f->group[VIS_GROUP_TREBLE]);
        if (g > 0.01f)
            ribbon_draw(&s->rb, rc, s->pts, VIS_WAVE_LEN, thick * 5.0f, col, g * 0.6f, 1.0f, 1);
        ribbon_draw(&s->rb, rc, s->pts, VIS_WAVE_LEN, thick, core, 1.0f, 0.0f, 0);
    }
}

static void scope_destroy(void *st)
{
    scope_state *s = st;
    ribbon_free(&s->rb);
    free(s);
}

/* ---------------------------------------------------------------- radial -- */

typedef struct {
    vis_prog p;
    GLint u_radius, u_length, u_gap, u_angle, u_pulse_amt;
    float angle;
} radial_state;

static int radial_init(void **st, render_ctx *rc)
{
    radial_state *s = calloc(1, sizeof *s);
    if (!s || prog_build(&s->p, "radial", shader_common_vert, shader_radial_frag, NULL)) {
        free(s);
        return -1;
    }
#define U(n) s->n = prog_u(&s->p, #n)
    U(u_radius); U(u_length); U(u_gap); U(u_angle); U(u_pulse_amt);
#undef U
    *st = s;
    return 0;
}

static void radial_draw(void *st, render_ctx *rc)
{
    radial_state *s = st;
    float spin = rc_param(rc, MODE_RADIAL, "spin");
    s->angle = fmodf(s->angle + rc->dt * spin * (0.1f + 1.5f * rc->af->group[VIS_GROUP_MID]), 6.2831853f);
    rc_use(rc, &s->p);
    glUniform1f(s->u_radius, rc_param(rc, MODE_RADIAL, "radius"));
    glUniform1f(s->u_length, rc_param(rc, MODE_RADIAL, "length"));
    glUniform1f(s->u_gap, rc_param(rc, MODE_RADIAL, "gap"));
    glUniform1f(s->u_angle, s->angle);
    glUniform1f(s->u_pulse_amt, rc_param(rc, MODE_RADIAL, "pulse"));
    quad_draw();
}

static void radial_destroy(void *st)
{
    radial_state *s = st;
    prog_free(&s->p);
    free(s);
}

/* ----------------------------------------------------------- spectrogram -- */

#define HIST_ROWS 256

typedef struct {
    vis_prog p;
    GLint u_hist, u_head, u_dir, u_contrast;
    GLuint hist;
    int head;
    float acc;
} spec_state;

static int spec_init(void **st, render_ctx *rc)
{
    spec_state *s = calloc(1, sizeof *s);
    if (!s || prog_build(&s->p, "spectrogram", shader_common_vert, shader_spectrogram_frag, NULL)) {
        free(s);
        return -1;
    }
#define U(n) s->n = prog_u(&s->p, #n)
    U(u_hist); U(u_head); U(u_dir); U(u_contrast);
#undef U
    s->hist = lum_texture(VIS_MAX_BANDS, HIST_ROWS, GL_REPEAT);
    *st = s;
    return 0;
}

static void spec_draw(void *st, render_ctx *rc)
{
    spec_state *s = st;
    const audio_frame *f = rc->af;
    float rows_per_s = HIST_ROWS / rc_param(rc, MODE_SPECTROGRAM, "seconds");
    s->acc += rc->dt * rows_per_s;
    uint8_t row[VIS_MAX_BANDS] = { 0 };
    for (int i = 0; i < f->num_bands; i++)
        row[i] = (uint8_t)(fminf(fmaxf(f->bands[i], 0), 1) * 255.0f);
    glBindTexture(GL_TEXTURE_2D, s->hist);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    int pushed = 0;
    while (s->acc >= 1.0f && pushed < 16) {
        s->head = (s->head + 1) % HIST_ROWS;
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, s->head, VIS_MAX_BANDS, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE, row);
        s->acc -= 1.0f;
        pushed++;
    }
    if (s->acc > 1.0f) s->acc = 0;

    rc_use(rc, &s->p);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, s->hist);
    glUniform1i(s->u_hist, 3);
    glUniform1f(s->u_head, (s->head + 0.5f) / HIST_ROWS);
    glUniform1f(s->u_dir, rc_param(rc, MODE_SPECTROGRAM, "direction"));
    glUniform1f(s->u_contrast, rc_param(rc, MODE_SPECTROGRAM, "contrast"));
    quad_draw();
}

static void spec_destroy(void *st)
{
    spec_state *s = st;
    prog_free(&s->p);
    glDeleteTextures(1, &s->hist);
    free(s);
}

const mode_impl MODE_BARS_IMPL = { bars_init, bars_draw, bars_destroy };
const mode_impl MODE_SCOPE_IMPL = { scope_init, scope_draw, scope_destroy };
const mode_impl MODE_RADIAL_IMPL = { radial_init, radial_draw, radial_destroy };
const mode_impl MODE_SPECTROGRAM_IMPL = { spec_init, spec_draw, spec_destroy };
