#include "render/palette.h"

static const palette BUILTIN[] = {
    { "Neon",      4, { 0x00f0ff, 0x7b2bff, 0xff2bd6, 0xfff23a } },
    { "Sunset",    5, { 0x2a0845, 0x7a1f5c, 0xd6455a, 0xff8c42, 0xffd166 } },
    { "Ocean",     4, { 0x021b33, 0x035e7b, 0x14b8a6, 0xb6f5ec } },
    { "Fire",      5, { 0x1a0000, 0x7a0b00, 0xe0390b, 0xffa41b, 0xfff4b0 } },
    { "Forest",    4, { 0x0b2414, 0x1f6b3a, 0x7cc36b, 0xe4f5a1 } },
    { "Mono",      2, { 0x202020, 0xffffff } },
    { "Vaporwave", 4, { 0x2d1b69, 0xff6ad5, 0x8795e8, 0x94d0ff } },
    { "Ice",       4, { 0x0a1a2f, 0x2f6fb5, 0x9fd3ff, 0xffffff } },
};

int palette_builtin_count(void)
{
    return (int)(sizeof BUILTIN / sizeof *BUILTIN);
}

const palette *palette_builtin(int i)
{
    if (i < 0 || i >= palette_builtin_count())
        return 0;
    return &BUILTIN[i];
}

void palette_bake(const palette *p, uint8_t out[PALETTE_LUT_SIZE * 3])
{
    if (p->count < 2) {
        for (int i = 0; i < PALETTE_LUT_SIZE; i++)
            for (int c = 0; c < 3; c++)
                out[i * 3 + c] = p->count == 1 ? (p->stops[0] >> (16 - 8 * c)) & 0xff : 0;
        return;
    }
    int segs = p->count - 1;
    for (int i = 0; i < PALETTE_LUT_SIZE; i++) {
        float t = (float)i / (PALETTE_LUT_SIZE - 1) * segs;
        int s = (int)t;
        if (s >= segs) s = segs - 1;
        float f = t - s;
        uint32_t a = p->stops[s], b = p->stops[s + 1];
        for (int c = 0; c < 3; c++) {
            int shift = 16 - 8 * c;
            float ca = (a >> shift) & 0xff, cb = (b >> shift) & 0xff;
            out[i * 3 + c] = (uint8_t)(ca + (cb - ca) * f + 0.5f);
        }
    }
}

void palette_mix(const uint8_t *a, const uint8_t *b, float t, uint8_t *out)
{
    for (int i = 0; i < PALETTE_LUT_SIZE * 3; i++)
        out[i] = (uint8_t)(a[i] + (b[i] - a[i]) * t + 0.5f);
}
