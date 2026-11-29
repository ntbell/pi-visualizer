/* Extra modes: Feedback tunnel, Particles, Lissajous, VU meters. */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "modes/modes.h"
#include "render/ribbon.h"
#include "render/shader.h"
#include "shaders.h"

static void lut_color(const render_ctx *rc, float t, float out[3])
{
    t = t - floorf(t);
    int i = (int)(t * 255.0f);
    for (int c = 0; c < 3; c++)
        out[c] = rc->lut[i * 3 + c] / 255.0f;
}

static uint32_t rng_state = 0x9e3779b9u;
static float frand(void)
{
    rng_state ^= rng_state << 13;
    rng_state ^= rng_state >> 17;
    rng_state ^= rng_state << 5;
    return (rng_state >> 8) / 16777216.0f;
}

/* Mean level of bands [b0, b1). */
static float band_mean(const audio_frame *f, int b0, int b1)
{
    if (b1 <= b0) return 0;
    float s = 0;
    for (int i = b0; i < b1; i++) s += f->bands[i];
    return s / (b1 - b0);
}

/* ---------------------------------------------------------------- tunnel -- */

typedef struct {
    vis_prog p, blit;
    GLint u_prev, u_zoom, u_spin, u_warp, u_trail, u_ring, u_tex;
    render_target rt[2];
    int cur;
    float dir;
} tunnel_state;

static int tunnel_init(void **st, render_ctx *rc)
{
    tunnel_state *s = calloc(1, sizeof *s);
    if (!s) return -1;
    if (prog_build(&s->p, "tunnel", shader_common_vert, shader_tunnel_frag, NULL) ||
        prog_build(&s->blit, "blit", shader_common_vert, shader_blit_frag, NULL)) {
        prog_free(&s->p);
        free(s);
        return -1;
    }
#define U(n) s->n = prog_u(&s->p, #n)
    U(u_prev); U(u_zoom); U(u_spin); U(u_warp); U(u_trail); U(u_ring);
#undef U
    s->u_tex = prog_u(&s->blit, "u_tex");
    s->dir = 1;
    *st = s;
    return 0;
}

static void tunnel_draw(void *st, render_ctx *rc)
{
    tunnel_state *s = st;
    /* Feedback buffers at the area's full resolution (see PLAN.md §9 fill-rate note). */
    if (s->rt[0].w != rc->log_w || s->rt[0].h != rc->log_h) {
        rt_free(&s->rt[0]);
        rt_free(&s->rt[1]);
        if (rt_create(&s->rt[0], rc->log_w, rc->log_h) || rt_create(&s->rt[1], rc->log_w, rc->log_h))
            return;
    }
    const audio_frame *f = rc->af;
    if (f->onsets[VIS_GROUP_MID] % 8 == 7 && f->pulse[VIS_GROUP_MID] > 0.99f)
        s->dir = -s->dir;   /* occasionally reverse spin on a mid beat */

    int next = s->cur ^ 1;
    glBindFramebuffer(GL_FRAMEBUFFER, s->rt[next].fbo);
    glViewport(0, 0, s->rt[next].w, s->rt[next].h);
    rc_use_offscreen(rc, &s->p, s->rt[next].w, s->rt[next].h);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, s->rt[s->cur].tex);
    glUniform1i(s->u_prev, 3);
    float zoom = 1.004f + rc_param(rc, MODE_TUNNEL, "zoom") *
                 (0.05f * f->group[VIS_GROUP_BASS] + 0.035f * f->pulse[VIS_GROUP_BASS]);
    float spin = s->dir * rc_param(rc, MODE_TUNNEL, "spin") * (0.002f + 0.04f * f->group[VIS_GROUP_MID]);
    glUniform1f(s->u_zoom, zoom);
    glUniform1f(s->u_spin, spin);
    glUniform1f(s->u_warp, rc_param(rc, MODE_TUNNEL, "warp") * (0.2f + 2.0f * f->group[VIS_GROUP_TREBLE]));
    glUniform1f(s->u_trail, rc_param(rc, MODE_TUNNEL, "trail"));
    glUniform1f(s->u_ring, rc_param(rc, MODE_TUNNEL, "ring"));
    quad_draw();
    s->cur = next;

    rc_bind_screen(rc);
    rc_use(rc, &s->blit);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, s->rt[s->cur].tex);
    glUniform1i(s->u_tex, 3);
    quad_draw();
}

static void tunnel_destroy(void *st)
{
    tunnel_state *s = st;
    prog_free(&s->p);
    prog_free(&s->blit);
    rt_free(&s->rt[0]);
    rt_free(&s->rt[1]);
    free(s);
}

/* ------------------------------------------------------------- particles -- */

#define MAX_PARTICLES 4000
#define EMITTERS 8

typedef struct { float x, y, vx, vy, life, max, t, size; } particle;

typedef struct {
    vis_prog p;
    GLuint vbo;
    particle pt[MAX_PARTICLES];
    int n;
    float prev[EMITTERS], debt[EMITTERS], spin;
    float verts[MAX_PARTICLES * 7];
} particles_state;

static int particles_init(void **st, render_ctx *rc)
{
    particles_state *s = calloc(1, sizeof *s);
    if (!s || prog_build(&s->p, "particles", shader_particles_vert, shader_particles_frag, NULL)) {
        free(s);
        return -1;
    }
    glGenBuffers(1, &s->vbo);
    *st = s;
    return 0;
}

static void spawn(particles_state *s, int e, float lvl, int layout, float speed, float size, float aspect, int cap)
{
    if (s->n >= cap) return;
    particle *p = &s->pt[s->n++];
    float v = (0.2f + 0.9f * lvl) * speed * (0.6f + 0.6f * frand());
    if (layout == 0) {
        p->x = (e + 0.2f + 0.6f * frand()) / EMITTERS;
        p->y = 0.02f;
        float a = (frand() - 0.5f) * 0.7f;
        p->vx = sinf(a) * v / aspect;
        p->vy = cosf(a) * v;
    } else {
        float a = (e + frand()) / EMITTERS * 6.2831853f + s->spin;
        p->x = 0.5f;
        p->y = 0.5f;
        p->vx = sinf(a) * v * 0.6f / aspect;
        p->vy = cosf(a) * v * 0.6f;
    }
    p->max = p->life = 1.2f + 1.8f * frand();
    p->t = (e + 0.8f * frand()) / EMITTERS;
    p->size = size * (0.6f + 0.8f * frand()) * (1.0f + lvl);   /* times screen scale in draw */
}

static void particles_draw(void *st, render_ctx *rc)
{
    particles_state *s = st;
    const audio_frame *f = rc->af;
    int cap = (int)rc_param(rc, MODE_PARTICLES, "count");
    float size = rc_param(rc, MODE_PARTICLES, "size");
    float speed = rc_param(rc, MODE_PARTICLES, "speed");
    float burst = rc_param(rc, MODE_PARTICLES, "burst");
    float gravity = rc_param(rc, MODE_PARTICLES, "gravity");
    int layout = (int)rc_param(rc, MODE_PARTICLES, "layout");
    float aspect = (float)rc->log_w / rc->log_h;
    float px_scale = (float)rc->fb_h / 1080.0f * 1.6f * rc->pixel_scale;   /* sizes are tuned for 1080p */
    float dt = rc->dt;
    s->spin += dt * 0.1f;

    /* Emit: each emitter follows its own slice of the spectrum. */
    int nb = f->num_bands > 0 ? f->num_bands : 64;
    for (int e = 0; e < EMITTERS; e++) {
        float lvl = band_mean(f, e * nb / EMITTERS, (e + 1) * nb / EMITTERS);
        float rate = cap / (float)EMITTERS * 1.2f * lvl * lvl;
        s->debt[e] += rate * dt;
        float rise = lvl - s->prev[e];
        if (rise > 0.12f && rc->new_audio)
            s->debt[e] += burst * 80.0f * rise;
        s->prev[e] = lvl;
        while (s->debt[e] >= 1.0f) {
            spawn(s, e, lvl, layout, speed, size, aspect, cap);
            s->debt[e] -= 1.0f;
        }
        if (s->debt[e] > 200) s->debt[e] = 200;
    }

    /* Simulate and build vertices; dead particles are swapped out. */
    float *v = s->verts;
    for (int i = 0; i < s->n;) {
        particle *p = &s->pt[i];
        p->life -= dt;
        p->vy -= gravity * 0.6f * dt;
        p->x += p->vx * dt;
        p->y += p->vy * dt;
        if (p->life <= 0 || p->x < -0.1f || p->x > 1.1f || p->y < -0.1f || p->y > 1.1f) {
            *p = s->pt[--s->n];
            continue;
        }
        float rgb[3];
        lut_color(rc, p->t, rgb);
        float a = p->life / p->max;
        v[0] = p->x; v[1] = p->y;
        v[2] = rgb[0]; v[3] = rgb[1]; v[4] = rgb[2]; v[5] = a;
        v[6] = p->size * px_scale;
        v += 7;
        i++;
    }
    if (s->n == 0) return;

    rc_use(rc, &s->p);
#ifdef __APPLE__
    glEnable(0x8642);   /* GL_VERTEX_PROGRAM_POINT_SIZE (desktop GL only) */
    glEnable(0x8861);   /* GL_POINT_SPRITE */
#endif
    glBindBuffer(GL_ARRAY_BUFFER, s->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(float) * 7 * s->n), s->verts, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void *)0);
    glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void *)(2 * sizeof(float)));
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 7 * sizeof(float), (void *)(6 * sizeof(float)));
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDrawArrays(GL_POINTS, 0, s->n);
    glDisable(GL_BLEND);
    glDisableVertexAttribArray(1);
    glDisableVertexAttribArray(2);
}

static void particles_destroy(void *st)
{
    particles_state *s = st;
    prog_free(&s->p);
    glDeleteBuffers(1, &s->vbo);
    free(s);
}

/* ------------------------------------------------------------- lissajous -- */

#define LISS_HIST 12

typedef struct {
    ribbon rb;
    float hist[LISS_HIST][VIS_WAVE_LEN];
    int head, filled;
    float pts[VIS_WAVE_LEN * 2];
} liss_state;

static int liss_init(void **st, render_ctx *rc)
{
    liss_state *s = calloc(1, sizeof *s);
    if (!s || ribbon_init(&s->rb)) {
        free(s);
        return -1;
    }
    *st = s;
    return 0;
}

static void liss_draw(void *st, render_ctx *rc)
{
    liss_state *s = st;
    const audio_frame *f = rc->af;
    if (rc->new_audio || s->filled == 0) {
        s->head = (s->head + 1) % LISS_HIST;
        /* 5-tap smoothing tames cymbal hiss so the figure stays readable. */
        float *h = s->hist[s->head];
        for (int i = 0; i < VIS_WAVE_LEN; i++) {
            float acc = 0;
            for (int k = -2; k <= 2; k++) {
                int j = i + k < 0 ? 0 : i + k >= VIS_WAVE_LEN ? VIS_WAVE_LEN - 1 : i + k;
                acc += f->wave[j];
            }
            h[i] = acc * 0.2f;
        }
        if (s->filled < LISS_HIST) s->filled++;
    }
    int delay = (int)rc_param(rc, MODE_LISSAJOUS, "delay");
    int max_trails = (int)rc_param(rc, MODE_LISSAJOUS, "trails");
    float thick = rc_param(rc, MODE_LISSAJOUS, "thickness") * (1.0f + 0.8f * f->group[VIS_GROUP_TREBLE]);
    float zoom = rc_param(rc, MODE_LISSAJOUS, "zoom");
    float ang = 0.785398f + rc_param(rc, MODE_LISSAJOUS, "spin") * rc->time;
    /* Trail length follows the bass. */
    int trails = 1 + (int)lroundf((max_trails - 1) * (0.25f + 0.75f * f->group[VIS_GROUP_BASS]));
    if (trails > s->filled) trails = s->filled;
    float mn = (float)(rc->log_w < rc->log_h ? rc->log_w : rc->log_h);
    float scale = zoom * 0.6f * (0.85f + 0.3f * f->level);
    float sx = scale * mn / rc->log_w, sy = scale * mn / rc->log_h;
    float ca = cosf(ang), sa = sinf(ang);

    for (int k = trails - 1; k >= 0; k--) {
        const float *w = s->hist[(s->head - k + LISS_HIST) % LISS_HIST];
        int n = 0;
        for (int i = delay; i < VIS_WAVE_LEN; i++) {
            float x = w[i], y = w[i - delay];
            float rx = x * ca - y * sa, ry = x * sa + y * ca;
            s->pts[n * 2] = 0.5f + rx * sx;
            s->pts[n * 2 + 1] = 0.5f + ry * sy;
            n++;
        }
        float rgb[3];
        lut_color(rc, 0.1f + 0.8f * f->centroid + 0.07f * k, rgb);
        float a = powf(1.0f - (float)k / trails, 1.5f);
        if (k == 0)
            ribbon_draw(&s->rb, rc, s->pts, n, thick * 4.0f, rgb, 0.35f * (0.4f + f->level), 1.0f, 1);
        ribbon_draw(&s->rb, rc, s->pts, n, thick, rgb, a, 0.0f, 1);
    }
}

static void liss_destroy(void *st)
{
    liss_state *s = st;
    ribbon_free(&s->rb);
    free(s);
}

/* -------------------------------------------------------------------- vu -- */

static const float VU_EDGES[8] = { 20, 60, 250, 500, 2000, 4000, 6000, 16000 };

typedef struct {
    vis_prog p;
    GLint u_v, u_p, u_style;
    float v[7], peak[7], peak_t[7];
} vu_state;

static int vu_init(void **st, render_ctx *rc)
{
    vu_state *s = calloc(1, sizeof *s);
    if (!s || prog_build(&s->p, "vu", shader_common_vert, shader_vu_frag, NULL)) {
        free(s);
        return -1;
    }
    s->u_v = prog_u(&s->p, "u_v");
    s->u_p = prog_u(&s->p, "u_p");
    s->u_style = prog_u(&s->p, "u_style");
    *st = s;
    return 0;
}

static void vu_draw(void *st, render_ctx *rc)
{
    vu_state *s = st;
    const audio_frame *f = rc->af;
    float damp = rc_param(rc, MODE_VU, "damping");
    float hold = rc_param(rc, MODE_VU, "peak_hold");
    float k = 1.0f - expf(-rc->dt / damp);
    for (int m = 0; m < 7; m++) {
        float sum = 0, best = 1e9f, nearest = 0;
        int cnt = 0;
        for (int b = 0; b < f->num_bands; b++) {
            float hz = f->band_hz[b];
            if (hz >= VU_EDGES[m] && hz < VU_EDGES[m + 1]) {
                sum += f->bands[b];
                cnt++;
            }
            float mid = sqrtf(VU_EDGES[m] * VU_EDGES[m + 1]);
            float d = fabsf(logf(hz / mid));
            if (d < best) { best = d; nearest = f->bands[b]; }
        }
        float target = cnt ? sum / cnt : nearest;
        s->v[m] += (target - s->v[m]) * k;
        if (s->v[m] >= s->peak[m]) {
            s->peak[m] = s->v[m];
            s->peak_t[m] = rc->time;
        } else if (rc->time - s->peak_t[m] > hold) {
            s->peak[m] = fmaxf(s->v[m], s->peak[m] - rc->dt * 0.5f);
        }
    }
    rc_use(rc, &s->p);
    glUniform1fv(s->u_v, 7, s->v);
    glUniform1fv(s->u_p, 7, s->peak);
    glUniform1f(s->u_style, rc_param(rc, MODE_VU, "style"));
    quad_draw();
}

static void vu_destroy(void *st)
{
    vu_state *s = st;
    prog_free(&s->p);
    free(s);
}

const mode_impl MODE_TUNNEL_IMPL = { tunnel_init, tunnel_draw, tunnel_destroy };
const mode_impl MODE_PARTICLES_IMPL = { particles_init, particles_draw, particles_destroy };
const mode_impl MODE_LISSAJOUS_IMPL = { liss_init, liss_draw, liss_destroy };
const mode_impl MODE_VU_IMPL = { vu_init, vu_draw, vu_destroy };
