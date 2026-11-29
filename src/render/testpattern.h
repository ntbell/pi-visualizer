/* Milestone-1 test pattern: framing grid plus live audio readouts. Also the
 * template every later mode follows (init / draw / destroy). */
#ifndef VIS_TESTPATTERN_H
#define VIS_TESTPATTERN_H

#include "audio/audio_frame.h"
#include "render/gl.h"
#include "render/palette.h"

typedef struct {
    GLuint prog, bands_tex, wave_tex, palette_tex;
    GLint u_res, u_time, u_bands, u_wave, u_palette, u_nbands, u_group, u_pulse, u_centroid, u_silent;
} testpattern;

int  testpattern_init(testpattern *tp, const palette *pal);
void testpattern_draw(testpattern *tp, const audio_frame *f, int width, int height, float time);
void testpattern_destroy(testpattern *tp);

#endif
