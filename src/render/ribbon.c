#include "render/ribbon.h"

#include <math.h>
#include <string.h>

#include "shaders.h"

int ribbon_init(ribbon *rb)
{
    memset(rb, 0, sizeof *rb);
    if (prog_build(&rb->prog, "ribbon", shader_ribbon_vert, shader_ribbon_frag, NULL))
        return -1;
    rb->u_color = prog_u(&rb->prog, "u_color");
    rb->u_alpha = prog_u(&rb->prog, "u_alpha");
    rb->u_soft = prog_u(&rb->prog, "u_soft");
    glGenBuffers(1, &rb->vbo);
    return 0;
}

void ribbon_free(ribbon *rb)
{
    prog_free(&rb->prog);
    if (rb->vbo) glDeleteBuffers(1, &rb->vbo);
    rb->vbo = 0;
}

void ribbon_draw(ribbon *rb, const render_ctx *rc, const float *pts, int n, float width,
                 const float rgb[3], float alpha, float soft, int additive)
{
    if (n < 2) return;
    if (n > RIBBON_MAX_POINTS) n = RIBBON_MAX_POINTS;
    /* Work in pixels so the width is uniform regardless of the area's aspect. */
    float sx = (float)rc->log_w, sy = (float)rc->log_h, hw = width * 0.5f * rc->pixel_scale;
    float *v = rb->verts;
    for (int i = 0; i < n; i++) {
        int a = i > 0 ? i - 1 : i, b = i < n - 1 ? i + 1 : i;
        float dx = (pts[b * 2] - pts[a * 2]) * sx;
        float dy = (pts[b * 2 + 1] - pts[a * 2 + 1]) * sy;
        float len = sqrtf(dx * dx + dy * dy);
        float nx = len > 1e-6f ? -dy / len : 0.0f, ny = len > 1e-6f ? dx / len : 1.0f;
        float ox = nx * hw / sx, oy = ny * hw / sy;
        v[0] = pts[i * 2] + ox; v[1] = pts[i * 2 + 1] + oy; v[2] = 1.0f;
        v[3] = pts[i * 2] - ox; v[4] = pts[i * 2 + 1] - oy; v[5] = -1.0f;
        v += 6;
    }

    rc_use(rc, &rb->prog);
    glUniform3f(rb->u_color, rgb[0], rgb[1], rgb[2]);
    glUniform1f(rb->u_alpha, alpha);
    glUniform1f(rb->u_soft, soft);
    glBindBuffer(GL_ARRAY_BUFFER, rb->vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(sizeof(float) * 6 * n), rb->verts, GL_STREAM_DRAW);
    glEnableVertexAttribArray(0);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void *)0);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, 3 * sizeof(float), (void *)(2 * sizeof(float)));
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, additive ? GL_ONE : GL_ONE_MINUS_SRC_ALPHA);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, n * 2);
    glDisable(GL_BLEND);
    glDisableVertexAttribArray(1);
}
