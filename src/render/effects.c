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
} fx_variant;

struct fx_renderer {
    fx_variant v[2];        /* [0] sampler2D, [1] samplerExternalOES */
    GLuint black;           /* stand-in when there is no media yet */
    float seed;
    uint32_t last_mid_onsets;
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
#undef U
    v->built = 1;
    return 0;
}

fx_renderer *fx_create(void)
{
    fx_renderer *fx = calloc(1, sizeof *fx);
    if (!fx) return NULL;
    if (build_variant(&fx->v[0], 0)) {
        free(fx);
        return NULL;
    }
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
    quad_draw();
}
