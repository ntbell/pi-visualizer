#ifndef VIS_SHADER_H
#define VIS_SHADER_H

#include "render/gl.h"

/* Compile and link a program from GLSL ES 1.00 sources. Returns 0 on failure
 * (errors are printed). The attribute `a_pos` is bound to location 0. */
GLuint shader_program(const char *name, const char *vert_src, const char *frag_src);

/* A unit quad covering the screen, drawn as a triangle strip at attribute 0. */
void   quad_init(void);
void   quad_draw(void);

#endif
