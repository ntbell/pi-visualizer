/* Frame orchestration: owns the shared audio/palette textures, the screen
 * transform (rotation, flips, visualizer area), mode switching, palette cycling,
 * idle dimming and the overlay. Modes draw through a render_ctx. */
#ifndef VIS_RENDERER_H
#define VIS_RENDERER_H

#include "audio/audio_frame.h"
#include "config/config.h"
#include "render/gl.h"

struct media_lib;

/* Uniform locations every program built with shaders/common.glsl may use. */
typedef struct {
    GLuint prog;
    GLint xm, xt, res, time, bands, wave, palette, nbands, group, pulse, centroid, level, flux, bright;
} vis_prog;

int  prog_build(vis_prog *p, const char *name, const char *vert, const char *frag, const char *defines);
void prog_free(vis_prog *p);
static inline GLint prog_u(const vis_prog *p, const char *name) { return glGetUniformLocation(p->prog, name); }

/* Offscreen render target (RGBA8 texture + FBO). */
typedef struct { GLuint fbo, tex; int w, h; } render_target;
int  rt_create(render_target *rt, int w, int h);
void rt_free(render_target *rt);

typedef struct render_ctx {
    const audio_frame *af;
    const vis_config *cfg;
    struct media_lib *media;
    float time, dt;             /* seconds since start, seconds since last frame */
    int fb_w, fb_h;             /* physical framebuffer */
    int log_w, log_h;           /* the mode's area, in logical (rotated) pixels */
    float xm[4], xt[2];         /* area transform: a_pos (0..1) -> clip */
    GLuint bands_tex, wave_tex, palette_tex;
    uint8_t lut[256 * 3];       /* current palette on the CPU (particles etc.) */
    float bright;               /* brightness × idle dim */
    int new_audio;              /* a new analysis frame arrived since last draw */
    GLuint target_fbo;          /* where "the screen" is for this mode: 0, or the scale-down target */
    int target_w, target_h;
    float pixel_scale;          /* render pixels per screen pixel (render_scale); size sprites and lines by it */
} render_ctx;

/* Bind a program, set common uniforms and textures (units 0-2) for drawing
 * into the mode's area on screen. */
void rc_use(const render_ctx *rc, const vis_prog *p);
/* Same, but for drawing into an offscreen target of w×h (identity transform). */
void rc_use_offscreen(const render_ctx *rc, const vis_prog *p, int w, int h);
/* Transform for a sub-rectangle of the whole logical screen (x, y from top-left). */
void rc_rect_xform(const render_ctx *rc, const float rect[4], float xm[4], float xt[2]);
/* Bind the mode's output (the screen, or the scale-down target) and its viewport. */
void rc_bind_screen(const render_ctx *rc);
/* Mode parameter by key (schema default if unknown). */
float rc_param(const render_ctx *rc, int mode, const char *key);

/* Mode implementation hooks. */
typedef struct {
    int  (*init)(void **state, render_ctx *rc);
    void (*draw)(void *state, render_ctx *rc);
    void (*destroy)(void *state);
} mode_impl;

extern const mode_impl *const MODE_IMPLS[];   /* indexed by MODE_* */

typedef struct renderer renderer;

renderer *renderer_create(struct media_lib *media);
void      renderer_frame(renderer *r, const vis_config *cfg, const audio_frame *af,
                         int fb_w, int fb_h, double now);
void      renderer_destroy(renderer *r);

#endif
