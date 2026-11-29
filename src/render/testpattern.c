#include "render/testpattern.h"

#include <stdint.h>
#include <string.h>

#include "render/shader.h"
#include "shaders.h"   /* generated: embedded GLSL sources */

static GLuint data_texture(int width)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    uint8_t zero[VIS_WAVE_LEN > VIS_MAX_BANDS ? VIS_WAVE_LEN : VIS_MAX_BANDS];
    memset(zero, 0, sizeof zero);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_LUMINANCE, width, 1, 0, GL_LUMINANCE, GL_UNSIGNED_BYTE, zero);
    return t;
}

int testpattern_init(testpattern *tp, const palette *pal)
{
    memset(tp, 0, sizeof *tp);
    tp->prog = shader_program("testpattern", shader_fullscreen_vert, shader_testpattern_frag);
    if (!tp->prog)
        return -1;
#define U(name) tp->name = glGetUniformLocation(tp->prog, #name)
    U(u_res); U(u_time); U(u_bands); U(u_wave); U(u_palette);
    U(u_nbands); U(u_group); U(u_pulse); U(u_centroid); U(u_silent);
#undef U
    tp->bands_tex = data_texture(VIS_MAX_BANDS);
    tp->wave_tex = data_texture(VIS_WAVE_LEN);
    tp->palette_tex = palette_texture(pal);
    return 0;
}

static uint8_t to_u8(float v)
{
    if (v <= 0.0f) return 0;
    if (v >= 1.0f) return 255;
    return (uint8_t)(v * 255.0f + 0.5f);
}

void testpattern_draw(testpattern *tp, const audio_frame *f, int width, int height, float time)
{
    uint8_t bands[VIS_MAX_BANDS] = {0}, wave[VIS_WAVE_LEN];
    int nb = f->num_bands > 0 ? f->num_bands : 64;
    for (int i = 0; i < f->num_bands; i++)
        bands[i] = to_u8(f->bands[i]);
    for (int i = 0; i < VIS_WAVE_LEN; i++)
        wave[i] = to_u8(f->wave[i] * 0.5f + 0.5f);

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, tp->bands_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, VIS_MAX_BANDS, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE, bands);
    glActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, tp->wave_tex);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, VIS_WAVE_LEN, 1, GL_LUMINANCE, GL_UNSIGNED_BYTE, wave);
    glActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, tp->palette_tex);

    glViewport(0, 0, width, height);
    glUseProgram(tp->prog);
    glUniform2f(tp->u_res, (float)width, (float)height);
    glUniform1f(tp->u_time, time);
    glUniform1i(tp->u_bands, 0);
    glUniform1i(tp->u_wave, 1);
    glUniform1i(tp->u_palette, 2);
    /* The bands texture is VIS_MAX_BANDS wide; only the first nb texels are used. */
    glUniform1f(tp->u_nbands, (float)nb);
    glUniform3f(tp->u_group, f->group[0], f->group[1], f->group[2]);
    glUniform3f(tp->u_pulse, f->pulse[0], f->pulse[1], f->pulse[2]);
    glUniform1f(tp->u_centroid, f->centroid);
    glUniform1f(tp->u_silent, f->silent ? 1.0f : 0.0f);
    quad_draw();
}

void testpattern_destroy(testpattern *tp)
{
    glDeleteProgram(tp->prog);
    GLuint t[3] = { tp->bands_tex, tp->wave_tex, tp->palette_tex };
    glDeleteTextures(3, t);
}
