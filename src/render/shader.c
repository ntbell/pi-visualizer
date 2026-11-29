#include "render/shader.h"

#include <stdio.h>

#include "shaders.h"   /* generated: embedded GLSL sources */

/* Shaders are written in GLSL ES 1.00. On the Mac's desktop GL 2.1 the same
 * source compiles as GLSL 1.20; `precision` lines are guarded by #ifdef GL_ES. */
#ifdef VIS_GLES
static const char *VERSION = "#version 100\n";
#else
static const char *VERSION = "#version 120\n";
#endif

static GLuint compile(const char *name, GLenum type, const char **parts, int nparts)
{
    GLuint s = glCreateShader(type);
    glShaderSource(s, nparts, parts, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "shader %s (%s): %s\n", name,
                type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

static GLuint build(const char *name, const char *vert_src, const char *frag_src,
                    const char *defines, int with_common)
{
    const char *def = defines ? defines : "";
    const char *vparts[] = { VERSION, def, vert_src };
    const char *fparts[] = { VERSION, def, with_common ? shader_common : "", frag_src };
    GLuint vs = compile(name, GL_VERTEX_SHADER, vparts, 3);
    GLuint fs = compile(name, GL_FRAGMENT_SHADER, fparts, 4);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glBindAttribLocation(p, 0, "a_pos");
    glBindAttribLocation(p, 1, "a_attr1");
    glBindAttribLocation(p, 2, "a_attr2");
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[4096];
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "shader %s (link): %s\n", name, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

GLuint shader_program(const char *name, const char *vert_src, const char *frag_src, const char *defines)
{
    return build(name, vert_src, frag_src, defines, 1);
}

GLuint shader_program_raw(const char *name, const char *vert_src, const char *frag_src, const char *defines)
{
    return build(name, vert_src, frag_src, defines, 0);
}

static GLuint g_quad;

void quad_init(void)
{
    static const float verts[] = { 0, 0, 1, 0, 0, 1, 1, 1 };
    glGenBuffers(1, &g_quad);
    glBindBuffer(GL_ARRAY_BUFFER, g_quad);
    glBufferData(GL_ARRAY_BUFFER, sizeof verts, verts, GL_STATIC_DRAW);
}

void quad_draw(void)
{
    glBindBuffer(GL_ARRAY_BUFFER, g_quad);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}
