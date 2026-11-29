/* Color schemes: a gradient of 2–8 color stops, baked into a 256-entry RGB
 * lookup table that shaders sample with a 0..1 coordinate. No GL here. */
#ifndef VIS_PALETTE_H
#define VIS_PALETTE_H

#include <stdint.h>

#define PALETTE_MAX_STOPS 8
#define PALETTE_LUT_SIZE  256
#define PALETTE_NAME_MAX  32

typedef struct {
    char name[PALETTE_NAME_MAX];
    int count;
    uint32_t stops[PALETTE_MAX_STOPS];  /* 0xRRGGBB, evenly spaced */
} palette;

int            palette_builtin_count(void);
const palette *palette_builtin(int index);       /* NULL past the end */
void           palette_bake(const palette *p, uint8_t out_rgb[PALETTE_LUT_SIZE * 3]);
/* Blend two baked tables: out = a*(1-t) + b*t */
void           palette_mix(const uint8_t *a, const uint8_t *b, float t, uint8_t *out);

#endif
