/* One place to pull in OpenGL. Shared render code uses only the OpenGL ES 2.0
 * subset, which desktop OpenGL 2.1 on the Mac also provides. */
#ifndef VIS_GL_H
#define VIS_GL_H

#if defined(__APPLE__)
#  define GL_SILENCE_DEPRECATION
#  include <OpenGL/gl.h>
#else
#  define VIS_GLES 1
#  include <GLES2/gl2.h>
#endif

#endif
