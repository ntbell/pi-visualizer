#include "render/renderer.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "font8x8_basic.h"
#include "render/shader.h"
#include "shaders.h"

/* ------------------------------------------------------------ programs -- */

int prog_build(vis_prog *p, const char *name, const char *vert, const char *frag, const char *defines)
{
    memset(p, 0, sizeof *p);
    p->prog = shader_program(name, vert, frag, defines);
    if (!p->prog)
        return -1;
#define U(f, n) p->f = glGetUniformLocation(p->prog, n)
    U(xm, "u_xm"); U(xt, "u_xt"); U(res, "u_res"); U(time, "u_time");
    U(bands, "u_bands"); U(wave, "u_wave"); U(palette, "u_palette"); U(nbands, "u_nbands");
    U(group, "u_group"); U(pulse, "u_pulse"); U(centroid, "u_centroid"); U(level, "u_level");
    U(flux, "u_flux"); U(bright, "u_bright");
#undef U
    return 0;
}

void prog_free(vis_prog *p)
{
    if (p->prog) glDeleteProgram(p->prog);
    p->prog = 0;
}

int rt_create(render_target *rt, int w, int h)
{
    memset(rt, 0, sizeof *rt);
    rt->w = w;
    rt->h = h;
    glGenTextures(1, &rt->tex);
    glBindTexture(GL_TEXTURE_2D, rt->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glGenFramebuffers(1, &rt->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, rt->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, rt->tex, 0);
    int ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) {
        glViewport(0, 0, w, h);
        glClearColor(0, 0, 0, 1);
        glClear(GL_COLOR_BUFFER_BIT);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    if (!ok) {
        fprintf(stderr, "render: %dx%d render target unsupported\n", w, h);
        rt_free(rt);
        return -1;
    }
    return 0;
}

void rt_free(render_target *rt)
{
    if (rt->fbo) glDeleteFramebuffers(1, &rt->fbo);
    if (rt->tex) glDeleteTextures(1, &rt->tex);
    memset(rt, 0, sizeof *rt);
}

/* ------------------------------------------------------------ transforms -- */

/* Logical normalized point (y up) -> physical normalized point. */
static void map_point(const vis_config *c, float lx, float ly, float *px, float *py)
{
    if (c->display.flip_x) lx = 1.0f - lx;
    if (c->display.flip_y) ly = 1.0f - ly;
    switch (c->display.rotation) {
    case 90:  *px = ly;        *py = 1.0f - lx; break;
    case 180: *px = 1.0f - lx; *py = 1.0f - ly; break;
    case 270: *px = 1.0f - ly; *py = lx;        break;
    default:  *px = lx;        *py = ly;        break;
    }
}

void rc_rect_xform(const render_ctx *rc, const float rect[4], float xm[4], float xt[2])
{
    float x0 = rect[0], y0 = 1.0f - rect[1] - rect[3], w = rect[2], h = rect[3];
    float ax, ay, bx, by, cx, cy;
    map_point(rc->cfg, x0, y0, &ax, &ay);
    map_point(rc->cfg, x0 + w, y0, &bx, &by);
    map_point(rc->cfg, x0, y0 + h, &cx, &cy);
    xt[0] = ax * 2 - 1;
    xt[1] = ay * 2 - 1;
    xm[0] = (bx - ax) * 2;
    xm[1] = (by - ay) * 2;
    xm[2] = (cx - ax) * 2;
    xm[3] = (cy - ay) * 2;
}

static void set_common(const render_ctx *rc, const vis_prog *p, float w, float h)
{
    const audio_frame *f = rc->af;
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, rc->bands_tex);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, rc->wave_tex);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, rc->palette_tex);
    glUniform1i(p->bands, 0);
    glUniform1i(p->wave, 1);
    glUniform1i(p->palette, 2);
    glUniform2f(p->res, w, h);
    glUniform1f(p->time, rc->time);
    glUniform1f(p->nbands, (float)(f->num_bands > 0 ? f->num_bands : 64));
    glUniform3f(p->group, f->group[0], f->group[1], f->group[2]);
    glUniform3f(p->pulse, f->pulse[0], f->pulse[1], f->pulse[2]);
    glUniform1f(p->centroid, f->centroid);
    glUniform1f(p->level, f->level);
    glUniform1f(p->flux, f->flux);
    glUniform1f(p->bright, rc->bright);
}

void rc_use(const render_ctx *rc, const vis_prog *p)
{
    glUseProgram(p->prog);
    glUniform4f(p->xm, rc->xm[0], rc->xm[1], rc->xm[2], rc->xm[3]);
    glUniform2f(p->xt, rc->xt[0], rc->xt[1]);
    set_common(rc, p, (float)rc->log_w, (float)rc->log_h);
}

void rc_use_offscreen(const render_ctx *rc, const vis_prog *p, int w, int h)
{
    glUseProgram(p->prog);
    glUniform4f(p->xm, 2, 0, 0, 2);
    glUniform2f(p->xt, -1, -1);
    set_common(rc, p, (float)w, (float)h);
    /* Offscreen passes are composited later; don't dim them twice. */
    glUniform1f(p->bright, 1.0f);
}

void rc_bind_screen(const render_ctx *rc)
{
    glBindFramebuffer(GL_FRAMEBUFFER, rc->target_fbo);
    glViewport(0, 0, rc->target_w, rc->target_h);
}

float rc_param(const render_ctx *rc, int mode, const char *key)
{
    int i = param_index(mode, key);
    return i < 0 ? 0.0f : rc->cfg->mode_params[mode][i];
}

/* ------------------------------------------------------------- renderer -- */

struct renderer {
    struct media_lib *media;
    GLuint bands_tex, wave_tex, palette_tex, font_tex, text_tex;
    vis_prog text_prog, test_prog, blit_prog;
    render_target scaled;       /* scale-down target when a mode's render_scale < 1 */

    int mode;                   /* currently initialized mode, -1 none */
    void *mode_state;
    int mode_failed;            /* don't retry a failing mode every frame */

    uint64_t last_seq;
    double start, last;

    /* palette state */
    char pal_name[PALETTE_NAME_MAX];      /* config palette last seen */
    int pal_index;                        /* index in the cycling list */
    uint8_t lut_from[768], lut_to[768], lut[768];
    double fade_start;
    float fade_len;
    double next_cycle;
    uint32_t last_bass_onsets;

    float silent_for, idle;     /* idle dimming */
};

static GLuint data_texture(int w, int h, GLenum fmt, GLint filter, GLint wrap)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, wrap);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, wrap);
    int bpp = fmt == GL_RGB ? 3 : fmt == GL_RGBA ? 4 : 1;
    uint8_t *zero = calloc((size_t)w * h, bpp);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, fmt, w, h, 0, fmt, GL_UNSIGNED_BYTE, zero);
    free(zero);
    return t;
}

renderer *renderer_create(struct media_lib *media)
{
    renderer *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    r->media = media;
    r->mode = -1;
    r->idle = 1.0f;
    quad_init();

    r->bands_tex = data_texture(VIS_MAX_BANDS, 1, GL_LUMINANCE, GL_NEAREST, GL_CLAMP_TO_EDGE);
    r->wave_tex = data_texture(VIS_WAVE_LEN, 1, GL_LUMINANCE, GL_LINEAR, GL_CLAMP_TO_EDGE);
    r->palette_tex = data_texture(PALETTE_LUT_SIZE, 1, GL_RGB, GL_LINEAR, GL_CLAMP_TO_EDGE);
    r->text_tex = data_texture(128, 1, GL_LUMINANCE, GL_NEAREST, GL_CLAMP_TO_EDGE);

    /* Font atlas: 128 glyphs of 8x8 side by side. Bit 0 is the leftmost pixel. */
    uint8_t *atlas = calloc(1024 * 8, 1);
    for (int ch = 0; ch < 128; ch++)
        for (int y = 0; y < 8; y++)
            for (int x = 0; x < 8; x++)
                atlas[y * 1024 + ch * 8 + x] = (font8x8_basic[ch][y] >> x) & 1 ? 255 : 0;
    r->font_tex = data_texture(1024, 8, GL_LUMINANCE, GL_NEAREST, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, r->font_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 1024, 8, GL_LUMINANCE, GL_UNSIGNED_BYTE, atlas);
    free(atlas);

    if (prog_build(&r->text_prog, "text", shader_common_vert, shader_text_frag, NULL) ||
        prog_build(&r->test_prog, "testpattern", shader_common_vert, shader_testpattern_frag, NULL) ||
        prog_build(&r->blit_prog, "blit", shader_common_vert, shader_blit_frag, NULL)) {
        renderer_destroy(r);
        return NULL;
    }
    return r;
}

/* Palettes in cycling order: built-ins, then custom. */
static int palette_count(const vis_config *c) { return palette_builtin_count() + c->palette.ncustom; }
static const palette *palette_at(const vis_config *c, int i)
{
    int nb = palette_builtin_count();
    return i < nb ? palette_builtin(i) : &c->palette.custom[i - nb];
}

static void start_fade(renderer *r, const palette *to, double now, float len)
{
    memcpy(r->lut_from, r->lut, sizeof r->lut);
    palette_bake(to, r->lut_to);
    r->fade_start = now;
    r->fade_len = len;
}

static void upload_lut(renderer *r)
{
    glBindTexture(GL_TEXTURE_2D, r->palette_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, PALETTE_LUT_SIZE, 1, GL_RGB, GL_UNSIGNED_BYTE, r->lut);
}

static void update_palette(renderer *r, const vis_config *c, const audio_frame *af, double now)
{
    if (strcmp(r->pal_name, c->palette.name) != 0) {
        const palette *p = config_find_palette(c, c->palette.name);
        if (!p) p = palette_builtin(0);
        int first = r->pal_name[0] == 0;
        snprintf(r->pal_name, sizeof r->pal_name, "%s", c->palette.name);
        for (int i = 0; i < palette_count(c); i++)
            if (palette_at(c, i) == p) r->pal_index = i;
        if (first) {
            palette_bake(p, r->lut);
            memcpy(r->lut_to, r->lut, sizeof r->lut);
            r->fade_len = 0;
            upload_lut(r);
        } else {
            start_fade(r, p, now, 0.6f);
        }
        r->next_cycle = now + c->palette.cycle_s;
    }

    int advance = 0;
    if (c->palette.cycle == PCYCLE_TIME && now >= r->next_cycle)
        advance = 1;
    if (c->palette.cycle == PCYCLE_BEAT && af->onsets[VIS_GROUP_BASS] != r->last_bass_onsets &&
        now >= r->next_cycle - c->palette.cycle_s + 4.0)   /* at most every 4 s */
        advance = 1;
    r->last_bass_onsets = af->onsets[VIS_GROUP_BASS];
    if (c->palette.cycle == PCYCLE_OFF)
        r->next_cycle = now + c->palette.cycle_s;
    if (advance) {
        r->pal_index = (r->pal_index + 1) % palette_count(c);
        start_fade(r, palette_at(c, r->pal_index), now, c->palette.cycle == PCYCLE_BEAT ? 0.4f : 2.0f);
        r->next_cycle = now + c->palette.cycle_s;
    }

    if (r->fade_len > 0) {
        float t = (float)((now - r->fade_start) / r->fade_len);
        if (t >= 1) {
            t = 1;
            r->fade_len = 0;
        }
        palette_mix(r->lut_from, r->lut_to, t * t * (3 - 2 * t), r->lut);
        upload_lut(r);
    }
}

static void upload_audio(renderer *r, const audio_frame *af)
{
    uint8_t bands[VIS_MAX_BANDS] = { 0 }, wave[VIS_WAVE_LEN];
    for (int i = 0; i < af->num_bands && i < VIS_MAX_BANDS; i++)
        bands[i] = (uint8_t)(fminf(fmaxf(af->bands[i], 0), 1) * 255.0f + 0.5f);
    for (int i = 0; i < VIS_WAVE_LEN; i++)
        wave[i] = (uint8_t)(fminf(fmaxf(af->wave[i] * 0.5f + 0.5f, 0), 1) * 255.0f + 0.5f);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBindTexture(GL_TEXTURE_2D, r->bands_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, VIS_MAX_BANDS, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE, bands);
    glBindTexture(GL_TEXTURE_2D, r->wave_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, VIS_WAVE_LEN, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE, wave);
}

static void draw_overlay(renderer *r, render_ctx *rc)
{
    const vis_config *c = rc->cfg;
    char line[128] = "";
    if (c->overlay.text[0])
        snprintf(line, sizeof line, "%s", c->overlay.text);
    if (c->overlay.clock) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        char clk[16];
        if (c->overlay.clock_24h)
            snprintf(clk, sizeof clk, "%02d:%02d", tm.tm_hour, tm.tm_min);
        else
            snprintf(clk, sizeof clk, "%d:%02d %s", (tm.tm_hour + 11) % 12 + 1, tm.tm_min, tm.tm_hour < 12 ? "AM" : "PM");
        size_t n = strlen(line);
        snprintf(line + n, sizeof line - n, "%s%s", n ? "  " : "", clk);
    }
    int len = (int)strlen(line);
    if (len == 0)
        return;

    uint8_t codes[128] = { 0 };
    for (int i = 0; i < len; i++)
        codes[i] = (uint8_t)line[i] & 0x7f;
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glBindTexture(GL_TEXTURE_2D, r->text_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 128, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE, codes);

    /* Rectangle in logical screen fractions, square glyph cells. */
    int rot = c->display.rotation == 90 || c->display.rotation == 270;
    float sw = (float)(rot ? rc->fb_h : rc->fb_w), sh = (float)(rot ? rc->fb_w : rc->fb_h);
    float h = c->overlay.scale;
    float w = h * sh / sw * len;
    if (w > 0.94f) { h *= 0.94f / w; w = 0.94f; }
    float mx = 0.03f, my = 0.03f * sw / sh;
    float x = 0, y = 0;
    switch (c->overlay.position) {
    case OVL_TOP_LEFT:      x = mx;             y = my;             break;
    case OVL_TOP_RIGHT:     x = 1 - mx - w;     y = my;             break;
    case OVL_BOTTOM_LEFT:   x = mx;             y = 1 - my - h;     break;
    case OVL_BOTTOM_CENTER: x = (1 - w) / 2;    y = 1 - my - h;     break;
    default:                x = 1 - mx - w;     y = 1 - my - h;     break;
    }
    float rect[4] = { x, y, w, h };
    float xm[4], xt[2];
    rc_rect_xform(rc, rect, xm, xt);

    const vis_prog *p = &r->text_prog;
    glUseProgram(p->prog);
    glUniform4f(p->xm, xm[0], xm[1], xm[2], xm[3]);
    glUniform2f(p->xt, xt[0], xt[1]);
    /* Same common uniforms (glow from bass, color from centroid). */
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, rc->palette_tex);
    glUniform1i(p->palette, 2);
    glUniform3f(p->pulse, rc->af->pulse[0], rc->af->pulse[1], rc->af->pulse[2]);
    glUniform3f(p->group, rc->af->group[0], rc->af->group[1], rc->af->group[2]);
    glUniform1f(p->centroid, rc->af->centroid);
    glUniform1f(p->bright, rc->bright);
    glActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, r->font_tex);
    glUniform1i(prog_u(p, "u_font"), 3);
    glActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, r->text_tex);
    glUniform1i(prog_u(p, "u_text"), 4);
    glUniform1f(prog_u(p, "u_len"), (float)len);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    quad_draw();
    glDisable(GL_BLEND);
}

void renderer_frame(renderer *r, const vis_config *cfg, const audio_frame *af,
                    int fb_w, int fb_h, double now)
{
    if (r->start == 0) r->start = r->last = now;
    float dt = (float)(now - r->last);
    if (dt > 0.25f) dt = 0.25f;
    r->last = now;

    render_ctx rc;
    memset(&rc, 0, sizeof rc);
    rc.af = af;
    rc.cfg = cfg;
    rc.media = r->media;
    rc.time = (float)(now - r->start);
    rc.dt = dt;
    rc.fb_w = fb_w;
    rc.fb_h = fb_h;
    rc.bands_tex = r->bands_tex;
    rc.wave_tex = r->wave_tex;
    rc.palette_tex = r->palette_tex;
    rc.target_fbo = 0;
    rc.target_w = fb_w;
    rc.target_h = fb_h;
    rc.pixel_scale = 1.0f;

    rc.new_audio = af->seq != r->last_seq;
    if (rc.new_audio) {
        upload_audio(r, af);
        r->last_seq = af->seq;
    }
    update_palette(r, cfg, af, now);
    memcpy(rc.lut, r->lut, sizeof rc.lut);

    /* Idle dimming: fade to 15% after a stretch of silence, back quickly on sound. */
    r->silent_for = af->silent ? r->silent_for + dt : 0;
    float target = cfg->idle.dim_when_silent && r->silent_for > cfg->idle.after_s ? 0.15f : 1.0f;
    float tau = target < r->idle ? 3.0f : 0.3f;
    r->idle += (target - r->idle) * (1.0f - expf(-dt / tau));
    rc.bright = cfg->display.brightness * r->idle;

    int rot = cfg->display.rotation == 90 || cfg->display.rotation == 270;
    int lw = rot ? fb_h : fb_w, lh = rot ? fb_w : fb_h;
    const float *area = cfg->display.test_pattern ? (const float[4]){ 0, 0, 1, 1 } : cfg->display.area;
    rc.log_w = (int)lroundf(area[2] * lw);
    rc.log_h = (int)lroundf(area[3] * lh);
    if (rc.log_w < 1) rc.log_w = 1;
    if (rc.log_h < 1) rc.log_h = 1;
    rc_rect_xform(&rc, area, rc.xm, rc.xt);

    rc_bind_screen(&rc);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);

    if (cfg->display.test_pattern) {
        rc_use(&rc, &r->test_prog);
        quad_draw();
    } else {
        /* Render scale (PLAN.md §9): a mode set below 1 draws into a smaller
         * offscreen target that is then scaled up into its area. */
        float scale = cfg->display.render_scale[cfg->mode];
        render_ctx mrc = rc;
        if (scale < 0.999f) {
            int sw = (int)lroundf(rc.log_w * scale), sh = (int)lroundf(rc.log_h * scale);
            if (sw < 16) sw = 16;
            if (sh < 16) sh = 16;
            if (r->scaled.w != sw || r->scaled.h != sh) {
                rt_free(&r->scaled);
                if (rt_create(&r->scaled, sw, sh) != 0) scale = 1.0f;
            }
            if (scale < 0.999f) {
                mrc.log_w = sw;
                mrc.log_h = sh;
                mrc.xm[0] = 2; mrc.xm[1] = 0; mrc.xm[2] = 0; mrc.xm[3] = 2;
                mrc.xt[0] = -1; mrc.xt[1] = -1;
                mrc.target_fbo = r->scaled.fbo;
                mrc.target_w = sw;
                mrc.target_h = sh;
                mrc.pixel_scale = scale;
                rc_bind_screen(&mrc);
                glClear(GL_COLOR_BUFFER_BIT);
            }
        } else if (r->scaled.fbo) {
            rt_free(&r->scaled);
        }

        if (cfg->mode != r->mode) {
            if (r->mode >= 0 && MODE_IMPLS[r->mode]->destroy)
                MODE_IMPLS[r->mode]->destroy(r->mode_state);
            r->mode_state = NULL;
            r->mode = cfg->mode;
            r->mode_failed = MODE_IMPLS[r->mode]->init(&r->mode_state, &mrc) != 0;
            if (r->mode_failed)
                fprintf(stderr, "render: mode %s failed to start\n", MODES[r->mode].id);
            else
                fprintf(stderr, "render: mode %s\n", MODES[r->mode].id);
        }
        if (!r->mode_failed) {
            MODE_IMPLS[r->mode]->draw(r->mode_state, &mrc);
            rc_bind_screen(&rc);
            if (mrc.target_fbo) {
                render_ctx brc = rc;
                brc.bright = 1.0f;      /* the mode already applied brightness */
                rc_use(&brc, &r->blit_prog);
                glActiveTexture(GL_TEXTURE3);
                glBindTexture(GL_TEXTURE_2D, r->scaled.tex);
                glUniform1i(prog_u(&r->blit_prog, "u_tex"), 3);
                quad_draw();
            }
        }
    }

    draw_overlay(r, &rc);
}

void renderer_destroy(renderer *r)
{
    if (!r) return;
    if (r->mode >= 0 && MODE_IMPLS[r->mode]->destroy)
        MODE_IMPLS[r->mode]->destroy(r->mode_state);
    prog_free(&r->text_prog);
    prog_free(&r->test_prog);
    prog_free(&r->blit_prog);
    rt_free(&r->scaled);
    GLuint t[] = { r->bands_tex, r->wave_tex, r->palette_tex, r->font_tex, r->text_tex };
    glDeleteTextures(5, t);
    free(r);
}
