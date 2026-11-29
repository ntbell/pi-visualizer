#include "render/shader.h"

#include <stdio.h>

/* Shaders are written in GLSL ES 1.00. On the Mac's desktop GL 2.1 the same
 * source compiles as GLSL 1.20; `precision` lines are guarded by #ifdef GL_ES. */
#ifdef VIS_GLES
static const char *PREAMBLE = "#version 100\n";
#else
static const char *PREAMBLE = "#version 120\n";
#endif

static GLuint compile(const char *name, GLenum type, const char *src)
{
    GLuint s = glCreateShader(type);
    const char *parts[2] = { PREAMBLE, src };
    glShaderSource(s, 2, parts, NULL);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetShaderInfoLog(s, sizeof log, NULL, log);
        fprintf(stderr, "shader %s (%s): %s\n", name,
                type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        glDeleteShader(s);
        return 0;
    }
    return s;
}

GLuint shader_program(const char *name, const char *vert_src, const char *frag_src)
{
    GLuint vs = compile(name, GL_VERTEX_SHADER, vert_src);
    GLuint fs = compile(name, GL_FRAGMENT_SHADER, frag_src);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return 0;
    }
    GLuint p = glCreateProgram();
    glAttachShader(p, vs);
    glAttachShader(p, fs);
    glBindAttribLocation(p, 0, "a_pos");
    glLinkProgram(p);
    glDeleteShader(vs);
    glDeleteShader(fs);
    GLint ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[2048];
        glGetProgramInfoLog(p, sizeof log, NULL, log);
        fprintf(stderr, "shader %s (link): %s\n", name, log);
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

static GLuint g_quad;

void quad_init(void)
{
    static const float verts[] = { -1, -1, 1, -1, -1, 1, 1, 1 };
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
