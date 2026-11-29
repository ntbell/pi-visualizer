/* Color schemes: a gradient of 2–8 color stops baked into a 256×1 RGB texture
 * that shaders sample with a 0..1 coordinate. */
#ifndef VIS_PALETTE_H
#define VIS_PALETTE_H

#include <stdint.h>

#include "render/gl.h"

#define PALETTE_MAX_STOPS 8
#define PALETTE_LUT_SIZE  256

typedef struct {
    const char *name;
    int count;
    uint32_t stops[PALETTE_MAX_STOPS];  /* 0xRRGGBB, evenly spaced */
} palette;

const palette *palette_builtin(int index);   /* NULL past the end */
const palette *palette_find(const char *name);
void           palette_bake(const palette *p, uint8_t out_rgb[PALETTE_LUT_SIZE * 3]);
GLuint         palette_texture(const palette *p);   /* creates a GL texture */
void           palette_update(GLuint tex, const palette *p);

#endif
