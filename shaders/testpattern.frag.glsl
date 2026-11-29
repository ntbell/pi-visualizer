// Test pattern: framing grid and border for lining the panel up in its frame,
// plus live audio readouts to check the analysis end to end.
//   - spectrum bars (all bands, palette colored)
//   - bass circle (size = bass level, ring flash = bass onset)
//   - three onset lamps top-left: bass / mid / treble
//   - waveform trace across the middle
//   - centroid marker (thin vertical line)
#ifdef GL_ES
#ifdef GL_FRAGMENT_PRECISION_HIGH
precision highp float;
#else
precision mediump float;
#endif
#endif

varying vec2 v_uv;

uniform vec2 u_res;
uniform float u_time;
uniform sampler2D u_bands;    // BAND_TEX_W x 1, luminance; first u_nbands texels used
const float BAND_TEX_W = 128.0;  // = VIS_MAX_BANDS
uniform sampler2D u_wave;     // 512 x 1, luminance, 0.5 = zero
uniform sampler2D u_palette;  // 256 x 1, rgb
uniform float u_nbands;
uniform vec3 u_group;         // bass, mid, treble levels
uniform vec3 u_pulse;         // bass, mid, treble onset pulses
uniform float u_centroid;
uniform float u_silent;

float box(vec2 p, vec2 lo, vec2 hi) {
    return step(lo.x, p.x) * step(p.x, hi.x) * step(lo.y, p.y) * step(p.y, hi.y);
}

void main() {
    vec2 px = v_uv * u_res;
    vec3 col = vec3(0.03, 0.03, 0.05);

    // Grid every 120 px and a 4 px border: check nothing is cropped by the frame.
    vec2 g = mod(px, 120.0);
    float grid = max(step(g.x, 1.5), step(g.y, 1.5));
    col += grid * 0.06;
    float border = 1.0 - box(px, vec2(4.0), u_res - 4.0);
    col = mix(col, vec3(1.0), border);

    // Spectrum bars in the bottom 55%.
    float n = u_nbands;
    float fx = v_uv.x * n;
    float bi = floor(fx);
    float inbar = step(0.12, fract(fx)) * step(fract(fx), 0.88);
    float level = texture2D(u_bands, vec2((bi + 0.5) / BAND_TEX_W, 0.5)).r;
    float top = 0.03 + level * 0.52;
    float bar = inbar * step(0.03, v_uv.y) * step(v_uv.y, top);
    vec3 barcol = texture2D(u_palette, vec2(v_uv.y / 0.55, 0.5)).rgb;
    col = mix(col, barcol, bar);

    // Waveform trace around y = 0.7.
    float w = texture2D(u_wave, vec2(v_uv.x, 0.5)).r * 2.0 - 1.0;
    float wy = 0.70 + w * 0.08;
    float trace = 1.0 - smoothstep(1.0, 3.0, abs(px.y - wy * u_res.y));
    col = mix(col, texture2D(u_palette, vec2(u_centroid, 0.5)).rgb, trace * 0.9);

    // Bass circle, top right.
    vec2 c = vec2(u_res.x - 260.0, u_res.y - 220.0);
    float d = length(px - c);
    float r = 60.0 + 120.0 * u_group.x;
    float disc = 1.0 - smoothstep(r - 2.0, r, d);
    float ring = (1.0 - smoothstep(2.0, 6.0, abs(d - (r + 18.0)))) * u_pulse.x;
    col = mix(col, texture2D(u_palette, vec2(0.15, 0.5)).rgb, disc * 0.85);
    col += ring;

    // Onset lamps, top left: bass, mid, treble.
    vec2 lamp = vec2(60.0, u_res.y - 120.0);
    col = mix(col, vec3(1.0, 0.2, 0.2), box(px, lamp, lamp + 60.0) * (0.15 + 0.85 * u_pulse.x));
    lamp.x += 90.0;
    col = mix(col, vec3(0.2, 1.0, 0.3), box(px, lamp, lamp + 60.0) * (0.15 + 0.85 * u_pulse.y));
    lamp.x += 90.0;
    col = mix(col, vec3(0.3, 0.5, 1.0), box(px, lamp, lamp + 60.0) * (0.15 + 0.85 * u_pulse.z));

    // Group level meters beside the lamps.
    vec2 m = vec2(360.0, u_res.y - 120.0);
    for (int i = 0; i < 3; i++) {
        float v = i == 0 ? u_group.x : (i == 1 ? u_group.y : u_group.z);
        col = mix(col, vec3(0.85), box(px, m, m + vec2(400.0 * v, 16.0)));
        m.y += 22.0;
    }

    // Centroid marker.
    float cm = 1.0 - smoothstep(0.0, 2.0, abs(px.x - u_centroid * u_res.x));
    col = mix(col, vec3(1.0, 1.0, 0.6), cm * 0.5 * step(0.58, v_uv.y) * step(v_uv.y, 0.62));

    // Dim slightly when silent so it's obvious the noise gate closed.
    col *= 1.0 - 0.35 * u_silent;
    gl_FragColor = vec4(col, 1.0);
}
