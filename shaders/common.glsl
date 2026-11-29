// Prepended to every fragment shader.
#ifdef GL_ES
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
#endif

varying vec2 v_uv;            // 0..1 across the mode's area (logical orientation)

uniform vec2 u_res;           // area size in logical pixels
uniform float u_time;
uniform sampler2D u_bands;    // BAND_TEX_W x 1, first u_nbands texels used
uniform sampler2D u_wave;     // 512 x 1, 0.5 = zero
uniform sampler2D u_palette;  // 256 x 1
uniform float u_nbands;
uniform vec3 u_group;         // bass, mid, treble levels 0..1
uniform vec3 u_pulse;         // bass, mid, treble onset pulses 0..1
uniform float u_centroid;     // spectral brightness 0..1
uniform float u_level;        // loudness 0..1
uniform float u_flux;         // spectral change 0..1
uniform float u_bright;       // global brightness (dimmer, idle dim)

const float BAND_TEX_W = 128.0;
const float TAU = 6.28318530718;

float band(float i) {
    return texture2D(u_bands, vec2((i + 0.5) / BAND_TEX_W, 0.5)).r;
}

// Level at position x (0 = lowest band, 1 = highest), interpolated.
float band_at(float x) {
    float f = clamp(x, 0.0, 1.0) * (u_nbands - 1.0);
    float i = floor(f);
    return mix(band(i), band(min(i + 1.0, u_nbands - 1.0)), f - i);
}

vec3 pal(float t) {
    return texture2D(u_palette, vec2(clamp(t, 0.0, 1.0), 0.5)).rgb;
}

float wave(float x) {
    return texture2D(u_wave, vec2(x, 0.5)).r * 2.0 - 1.0;
}

float hash(float n) {
    return fract(sin(n) * 43758.5453123);
}

vec4 vis_out(vec3 c) {
    return vec4(c * u_bright, 1.0);
}
