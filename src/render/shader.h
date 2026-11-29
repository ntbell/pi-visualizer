#ifndef VIS_SHADER_H
#define VIS_SHADER_H

#include "render/gl.h"

/* Compile and link a program from GLSL ES 1.00 sources.
 * `defines` (may be NULL) is inserted after the version line, e.g. "#define X 1\n".
 * The fragment source is prefixed with shaders/common.glsl.
 * Attributes a_pos, a_attr1, a_attr2 are bound to locations 0, 1, 2.
 * Returns 0 on failure (errors printed). */
GLuint shader_program(const char *name, const char *vert_src, const char *frag_src, const char *defines);

/* Same, but without the common fragment header (for raw shaders). */
GLuint shader_program_raw(const char *name, const char *vert_src, const char *frag_src, const char *defines);

/* A unit quad (0..1) drawn as a triangle strip at attribute 0. */
void   quad_init(void);
void   quad_draw(void);

#endif
