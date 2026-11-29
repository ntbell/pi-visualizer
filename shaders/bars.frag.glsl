// Bars: one per band. Styles: 0 straight (from bottom), 1 mirrored (bass in the
// middle, symmetric), 2 centered (grow up and down from the middle).
uniform sampler2D u_caps;   // peak cap heights, same layout as u_bands
uniform float u_style, u_gap, u_height, u_colorby, u_showcaps, u_glow;

void main() {
    float n = u_nbands;
    float fx = u_style == 1.0 ? abs(v_uv.x - 0.5) * 2.0 * n : v_uv.x * n;
    float i = min(floor(fx), n - 1.0);
    float f = fract(fx);
    float inbar = step(u_gap * 0.5, f) * step(f, 1.0 - u_gap * 0.5);

    float h = u_style == 2.0 ? abs(v_uv.y - 0.5) * 2.0 : v_uv.y;
    float v = band(i) * u_height;
    float cap = texture2D(u_caps, vec2((i + 0.5) / BAND_TEX_W, 0.5)).r * u_height;

    float t = u_colorby == 0.0 ? h / max(u_height, 0.01) : i / max(n - 1.0, 1.0);
    vec3 pc = pal(t);
    float bar = inbar * step(h, v);
    vec3 c = pc * bar * (1.0 + u_glow * u_pulse.x * 0.6);

    float capline = inbar * u_showcaps * step(cap, h) * step(h, cap + 0.012) * step(0.015, cap);
    c += pal(i / max(n - 1.0, 1.0)) * capline;

    // halo above each bar, stronger on bass beats
    float halo = inbar * (1.0 - bar) * exp(-max(h - v, 0.0) * 25.0) * u_glow * (0.15 + 0.6 * u_pulse.x);
    c += pc * halo;
    gl_FragColor = vis_out(c);
}
