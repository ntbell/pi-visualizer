#include "render/effects.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "render/shader.h"
#include "shaders.h"

#ifndef GL_TEXTURE_EXTERNAL_OES
#define GL_TEXTURE_EXTERNAL_OES 0x8D65
#endif

typedef struct {
    vis_prog p;
    int built, failed;
    GLint src, src2, fit, fit2, mix, trans, zoom, rgb, glitch, kaleido, kangle, displace;
    GLint vignette, edge, hue, overlay, seed, shake;
    GLint leak, color, tint, frame, protect, protect_on;
} fx_variant;

/* Bokeh: a few dozen soft discs drawn over the picture with additive blending. */
#define BOKEH_MAX 80
typedef struct { float x, y, vx, vy, life, max, t, size; } bokeh_dot;

struct fx_renderer {
    fx_variant v[2];        /* [0] sampler2D, [1] samplerExternalOES */
    GLuint black;           /* stand-in when there is no media yet */
    float seed;
    uint32_t last_mid_onsets;

    vis_prog dots;
    GLuint dots_vbo;
    bokeh_dot dot[BOKEH_MAX];
    int ndots;
    float debt;
    uint32_t last_treble_onsets;
    uint32_t rng;
    float verts[BOKEH_MAX * 7];
};

static int build_variant(fx_variant *v, int external)
{
    if (v->built) return 0;
    if (v->failed) return -1;
    const char *defs = external
        ? "#extension GL_OES_EGL_image_external : require\n#define SRC_EXTERNAL 1\n"
        : NULL;
    if (prog_build(&v->p, external ? "fx (external)" : "fx", shader_common_vert, shader_fx_frag, defs)) {
        v->failed = 1;
        return -1;
    }
#define U(f, n) v->f = prog_u(&v->p, n)
    U(src, "u_src"); U(src2, "u_src2"); U(fit, "u_fit"); U(fit2, "u_fit2"); U(mix, "u_mix");
    U(trans, "u_trans"); U(zoom, "u_zoom"); U(rgb, "u_rgb"); U(glitch, "u_glitch");
    U(kaleido, "u_kaleido"); U(kangle, "u_kangle"); U(displace, "u_displace");
    U(vignette, "u_vignette"); U(edge, "u_edge"); U(hue, "u_hue"); U(overlay, "u_overlay");
    U(seed, "u_seed"); U(shake, "u_shake");
    U(leak, "u_leak"); U(color, "u_color"); U(tint, "u_tint"); U(frame, "u_frame");
    U(protect, "u_protect"); U(protect_on, "u_protect_on");
#undef U
    v->built = 1;
    return 0;
}

fx_renderer *fx_create(void)
{
    fx_renderer *fx = calloc(1, sizeof *fx);
    if (!fx) return NULL;
    if (build_variant(&fx->v[0], 0) ||
        prog_build(&fx->dots, "bokeh", shader_particles_vert, shader_particles_frag, NULL)) {
        prog_free(&fx->v[0].p);
        free(fx);
        return NULL;
    }
    glGenBuffers(1, &fx->dots_vbo);
    fx->rng = 0x2545f491u;
    static const uint8_t px[3] = { 8, 8, 12 };
    glGenTextures(1, &fx->black);
    glBindTexture(GL_TEXTURE_2D, fx->black);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0, GL_RGB, GL_UNSIGNED_BYTE, px);
    return fx;
}

void fx_destroy(fx_renderer *fx)
{
    if (!fx) return;
    prog_free(&fx->v[0].p);
    prog_free(&fx->v[1].p);
    prog_free(&fx->dots);
    glDeleteBuffers(1, &fx->dots_vbo);
    glDeleteTextures(1, &fx->black);
    free(fx);
}

static float driver_value(const audio_frame *f, int d)
{
    switch (d) {
    case DRV_BASS: return f->group[VIS_GROUP_BASS];
    case DRV_MID: return f->group[VIS_GROUP_MID];
    case DRV_TREBLE: return f->group[VIS_GROUP_TREBLE];
    case DRV_BASS_BEAT: return f->pulse[VIS_GROUP_BASS];
    case DRV_MID_BEAT: return f->pulse[VIS_GROUP_MID];
    case DRV_TREBLE_BEAT: return f->pulse[VIS_GROUP_TREBLE];
    case DRV_LEVEL: return f->level;
    case DRV_CENTROID: return f->centroid;
    case DRV_SPECTRUM: return 0.5f + 0.5f * f->level;   /* per-position values come from the band texture */
    default: return 0;
    }
}

/* Area uv -> source uv for cover/contain plus slow drift. */
static void fit_uv(const render_ctx *rc, const fx_source *s, int fit, float drift, float out[4])
{
    float A = (float)rc->log_w / rc->log_h;
    float S = s->h > 0 ? (float)s->w / s->h : A;
    float sx = 1, sy = 1;
    if (fit == 0) {             /* cover: crop the long side */
        if (S > A) sx = A / S; else sy = S / A;
    } else {                    /* contain: letterbox */
        if (S > A) sy = S / A; else sx = A / S;
    }
    float z = 1.0f + drift * 0.08f * (0.5f + 0.5f * sinf(rc->time * 0.05f));
    sx /= z;
    sy /= z;
    float px = drift * 0.03f * sinf(rc->time * 0.031f), py = drift * 0.03f * cosf(rc->time * 0.023f);
    out[0] = sx;
    out[1] = sy;
    out[2] = 0.5f - sx * 0.5f + px;
    out[3] = 0.5f - sy * 0.5f + py;
}

static void bind_source(int unit, const fx_source *s, GLuint fallback)
{
    glActiveTexture(GL_TEXTURE0 + unit);
    if (s && s->tex)
        glBindTexture(s->external ? GL_TEXTURE_EXTERNAL_OES : GL_TEXTURE_2D, s->tex);
    else
        glBindTexture(GL_TEXTURE_2D, fallback);
}

static float frnd(fx_renderer *fx)
{
    fx->rng ^= fx->rng << 13;
    fx->rng ^= fx->rng >> 17;
    fx->rng ^= fx->rng << 5;
    return (fx->rng >> 8) / 16777216.0f;
}

/* Inside the protect rectangle (area coords, y from top)? */
static int in_protect(const vis_config *c, float x, float y_up)
{
    const float *r = c->protect.area;
    float y = 1.0f - y_up;
    return c->protect.enabled && x > r[0] && x < r[0] + r[2] && y > r[1] && y < r[1] + r[3];
}

static void bokeh_spawn(fx_renderer *fx, const vis_config *c, float px_scale)
{
    if (fx->ndots >= BOKEH_MAX) return;
    bokeh_dot *d = &fx->dot[fx->ndots];
    for (int tries = 0; tries < 10; tries++) {      /* prefer spots off the faces */
        d->x = frnd(fx);
        d->y = frnd(fx);
        if (!in_protect(c, d->x, d->y)) break;
    }
    d->vx = (frnd(fx) - 0.5f) * 0.02f;
    d->vy = 0.01f + 0.03f * frnd(fx);
    d->max = d->life = 3.0f + 3.0f * frnd(fx);
    d->t = frnd(fx);
    d->size = (24.0f + 60.0f * frnd(fx)) * px_scale;
    fx->ndots++;
}

static void bokeh_draw(fx_renderer *fx, render_ctx *rc, float strength, float drive)
{
    float px_scale = (float)rc->fb_h / 1080.0f * rc->pixel_scale;
    const audio_frame *f = rc->af;
    /* A gentle steady trickle that grows with loudness, plus a few on each hi-hat. */
    fx->debt += rc->dt * strength * 5.0f * (0.3f + f->level);
    if (f->onsets[VIS_GROUP_TREBLE] != fx->last_treble_onsets)
        fx->debt += strength * (1.0f + 3.0f * drive) * 1.5f;
    fx->last_treble_onsets = f->onsets[VIS_GROUP_TREBLE];
    while (fx->debt >= 1.0f) {
        bokeh_spawn(fx, rc->cfg, px_scale);
        fx->debt -= 1.0f;
    }
    if (fx->debt > 10) fx->debt = 10;

    float *v = fx->verts;
    int n = 0;
    for (int i = 0; i < fx->ndots;) {
        bokeh_dot *d = &fx->dot[i];
        d->life -= rc->dt;
        d->x += d->vx * rc->dt;
        d->y += d->vy * rc->dt;
        if (d->life <= 0) {
            *d = fx->dot[--fx->ndots];
            continue;
        }
        float age = 1.0f - d->life / d->max;
        float a = sinf(age * 3.14159265f) * 0.3f * (0.6f + 0.6f * f->group[VIS_GROUP_TREBLE]);
        int li = (int)(d->t * 255.0f);
        v[0] = d->x; v[1] = d->y;
        v[2] = rc->lut[li * 3] / 255.0f; v[3] = rc->lut[li * 3 + 1] / 255.0f; v[4] = rc->lut[li * 3 + 2] / 255.0f;
        v[5] = a;
        v[6] = d->size * (1.0f + 0.25f * f->pulse[VIS_GROUP_TREBLE]);
        v += 7;
        n++;
        i++;
    }
    if (n == 0) return;
    rc_use(rc, &fx->dots);
#ifdef __APPLE__
    glEnable(0x8642);   /* GL_VERTEX_PROGRAM_POINT_SIZE (desktop GL only) */
    glEnable(0x8861);   /* GL_POINT_SPRITE */
#endif
    glBindBuffer(GL_ARRAY_BUFFER, fx->dots_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(float) * 7 * n), fx->verts, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void *)0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void *)(2 * sizeof(float)));
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void *)(6 * sizeof(float)));
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDrawArrays(GL_POINTS, 0, n);
    glDisable(GL_BLEND);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
}

void fx_draw(fx_renderer *fx, render_ctx *rc, const fx_source *a, const fx_source *b,
             float mix, int transition, int fit, float drift)
{
    int external = a && a->tex && a->external;
    fx_variant *v = &fx->v[external];
    if (build_variant(v, external)) {
        v = &fx->v[0];
        external = 0;
    }
    const audio_frame *f = rc->af;
    const vis_config *c = rc->cfg;
    float amt[FX_COUNT];
    for (int i = 0; i < FX_COUNT; i++)
        amt[i] = c->fx[i].enabled ? c->fx[i].strength * driver_value(f, c->fx[i].driver) : 0.0f;

    if (amt[FX_GLITCH] > 0.02f && (f->onsets[VIS_GROUP_MID] != fx->last_mid_onsets || fmodf(rc->time, 0.1f) < rc->dt))
        fx->seed = fmodf(fx->seed + 17.31f, 1000.0f);
    fx->last_mid_onsets = f->onsets[VIS_GROUP_MID];
    float sh = amt[FX_SHAKE] * 0.02f;
    float shx = sh * ((float)(rand() % 1000) / 1000.0f - 0.5f), shy = sh * ((float)(rand() % 1000) / 1000.0f - 0.5f);

    rc_use(rc, &v->p);
    fx_source black = { fx->black, 0, 1, 1 };
    const fx_source *sa = a && a->tex ? a : &black;
    const fx_source *sb = b && b->tex ? b : NULL;
    bind_source(3, sa, fx->black);
    glUniform1i(v->src, 3);
    /* An external sampler can't sample a 2D texture, so a transition mixes
     * only between sources of the same kind. */
    if (sb && sb->external != sa->external) sb = NULL;
    bind_source(4, sb ? sb : sa, fx->black);
    glUniform1i(v->src2, 4);

    float fa[4], fb[4];
    fit_uv(rc, sa, fit, drift, fa);
    fit_uv(rc, sb ? sb : sa, fit, drift, fb);
    glUniform4f(v->fit, fa[0], fa[1], fa[2], fa[3]);
    glUniform4f(v->fit2, fb[0], fb[1], fb[2], fb[3]);
    glUniform1f(v->mix, sb ? mix : 0.0f);
    glUniform1f(v->trans, (float)transition);

    glUniform1f(v->zoom, amt[FX_ZOOM]);
    glUniform1f(v->rgb, amt[FX_RGB_SPLIT]);
    glUniform1f(v->glitch, amt[FX_GLITCH]);
    glUniform1f(v->kaleido, c->fx[FX_KALEIDO].enabled ? 1.0f : 0.0f);
    glUniform1f(v->kangle, rc->time * 0.1f + amt[FX_KALEIDO] * 1.5f);
    glUniform1f(v->displace, amt[FX_DISPLACE]);
    glUniform1f(v->vignette, c->fx[FX_VIGNETTE].enabled
                ? c->fx[FX_VIGNETTE].strength * (0.35f + 0.65f * driver_value(f, c->fx[FX_VIGNETTE].driver)) : 0.0f);
    glUniform1f(v->edge, amt[FX_EDGE_GLOW]);
    glUniform1f(v->hue, amt[FX_HUE]);
    glUniform1f(v->overlay, c->fx[FX_OVERLAY].enabled ? c->fx[FX_OVERLAY].strength : 0.0f);
    glUniform1f(v->seed, fx->seed);
    glUniform2f(v->shake, shx, shy);
    glUniform1f(v->leak, amt[FX_LIGHT_LEAK] * 0.9f);
    glUniform1f(v->color, amt[FX_COLOR]);
    glUniform1f(v->tint, c->fx[FX_COLOR].enabled ? c->fx[FX_COLOR].strength * 0.8f : 0.0f);
    glUniform1f(v->frame, amt[FX_FRAME]);
    const float *pr = c->protect.area;   /* x, y from top, w, h -> x0, y0, x1, y1 with y up */
    glUniform4f(v->protect, pr[0], 1.0f - pr[1] - pr[3], pr[0] + pr[2], 1.0f - pr[1]);
    glUniform1f(v->protect_on, c->protect.enabled ? 1.0f : 0.0f);
    quad_draw();

    if (c->fx[FX_BOKEH].enabled)
        bokeh_draw(fx, rc, c->fx[FX_BOKEH].strength, driver_value(f, c->fx[FX_BOKEH].driver));
    else
        fx->ndots = 0;
}
