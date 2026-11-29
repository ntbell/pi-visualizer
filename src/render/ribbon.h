/* Thick anti-aliased polylines (oscilloscope, Lissajous). Built on the CPU as
 * a triangle strip, so the width is exact in pixels on any GPU. */
#ifndef VIS_RIBBON_H
#define VIS_RIBBON_H

#include "render/renderer.h"

#define RIBBON_MAX_POINTS 1024

typedef struct {
    vis_prog prog;
    GLint u_color, u_alpha, u_soft;
    GLuint vbo;
    float verts[RIBBON_MAX_POINTS * 2 * 3];   /* x, y, edge per vertex */
} ribbon;

int  ribbon_init(ribbon *rb);
void ribbon_free(ribbon *rb);
/* pts: n points (x, y) in area coordinates 0..1. width in logical pixels.
 * soft: 0 crisp, 1 glow. Uses additive blending when `additive`. */
void ribbon_draw(ribbon *rb, const render_ctx *rc, const float *pts, int n, float width,
                 const float rgb[3], float alpha, float soft, int additive);

#endif
