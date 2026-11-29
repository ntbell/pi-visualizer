/* The audio-driven effect stack used by Video FX, Image FX and Slideshow FX. */
#ifndef VIS_EFFECTS_H
#define VIS_EFFECTS_H

#include "render/renderer.h"

typedef struct {
    GLuint tex;
    int external;       /* GL_TEXTURE_EXTERNAL_OES (Pi video) */
    int w, h;
} fx_source;

enum { TRANS_FADE, TRANS_ZOOM, TRANS_GLITCH };

typedef struct fx_renderer fx_renderer;

fx_renderer *fx_create(void);
void         fx_destroy(fx_renderer *fx);
/* Draw `a` (optionally transitioning to `b` by `mix`) into the mode's area with
 * all enabled effects. fit: 0 cover, 1 contain. drift: slow pan/zoom 0..1. */
void         fx_draw(fx_renderer *fx, render_ctx *rc, const fx_source *a, const fx_source *b,
                     float mix, int transition, int fit, float drift);

#endif
