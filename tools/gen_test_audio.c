/* Generate a synthetic test track (48 kHz mono 16-bit WAV) that exercises the
 * whole spectrum: kick on every beat, hi-hats on off-beats, a bass line, a
 * chord pad, and a slow sine sweep from 40 Hz to 12 kHz.
 *
 *   build/gen_test_audio OUT.wav [seconds]
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SR 48000

static void put16(FILE *f, uint16_t v) { fputc(v & 0xff, f); fputc(v >> 8, f); }
static void put32(FILE *f, uint32_t v) { put16(f, v & 0xffff); put16(f, v >> 16); }

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s OUT.wav [seconds]\n", argv[0]);
        return 2;
    }
    double secs = argc > 2 ? atof(argv[2]) : 30.0;
    uint32_t n = (uint32_t)(secs * SR);
    FILE *f = fopen(argv[1], "wb");
    if (!f) { perror(argv[1]); return 1; }

    fwrite("RIFF", 1, 4, f); put32(f, 36 + n * 2); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); put32(f, 16); put16(f, 1); put16(f, 1);
    put32(f, SR); put32(f, SR * 2); put16(f, 2); put16(f, 16);
    fwrite("data", 1, 4, f); put32(f, n * 2);

    const double beat = 60.0 / 120.0;                   /* 120 BPM */
    const double bass_notes[4] = { 55.0, 55.0, 73.4, 65.4 };
    const double chord[3] = { 220.0, 277.2, 329.6 };
    unsigned rng = 1;
    double p1 = 0, p2 = 0, sweep_phase = 0;

    for (uint32_t i = 0; i < n; i++) {
        double t = (double)i / SR;
        double tb = fmod(t, beat);
        int bar_beat = (int)(t / beat);

        double kick = 0.9 * exp(-tb * 14.0) * sin(2 * M_PI * (50.0 + 90.0 * exp(-tb * 30.0)) * tb);

        rng = rng * 1664525u + 1013904223u;
        double nz = ((rng >> 8) / 8388608.0) - 1.0;
        double hp = nz - 2 * p1 + p2;
        p2 = p1; p1 = nz;
        double th = fmod(t + beat / 2, beat);
        double hat = 0.12 * exp(-th * 45.0) * hp;

        double bn = bass_notes[(bar_beat / 2) % 4];
        double bass = 0.25 * sin(2 * M_PI * bn * t) * (0.6 + 0.4 * exp(-tb * 4.0));

        double pad = 0;
        for (int k = 0; k < 3; k++)
            pad += 0.05 * sin(2 * M_PI * chord[k] * t + k);

        double sweep_hz = 40.0 * pow(12000.0 / 40.0, fmod(t, 10.0) / 10.0);
        sweep_phase += 2 * M_PI * sweep_hz / SR;
        double sweep = 0.08 * sin(sweep_phase);

        double s = kick + hat + bass + pad + sweep;
        s = tanh(s);                                    /* gentle limiter */
        put16(f, (uint16_t)(int16_t)lrint(s * 30000.0));
    }
    fclose(f);
    fprintf(stderr, "wrote %s (%.0f s)\n", argv[1], secs);
    return 0;
}
