// Framing test pattern: a grid every 120 px and a 4 px border (to line the
// panel up in its frame), plus live audio readouts to check the mic.
float box(vec2 p, vec2 lo, vec2 hi) {
    return step(lo.x, p.x) * step(p.x, hi.x) * step(lo.y, p.y) * step(p.y, hi.y);
}

void main() {
    vec2 px = v_uv * u_res;
    vec3 col = vec3(0.03, 0.03, 0.05);

    vec2 g = mod(px, 120.0);
    col += max(step(g.x, 1.5), step(g.y, 1.5)) * 0.06;
    col = mix(col, vec3(1.0), 1.0 - box(px, vec2(4.0), u_res - 4.0));
    // center cross
    vec2 c0 = abs(px - u_res * 0.5);
    col = mix(col, vec3(0.6), step(min(c0.x, c0.y), 1.0) * step(max(c0.x, c0.y), 40.0));

    // spectrum, bottom 40%
    float n = u_nbands;
    float fx = v_uv.x * n;
    float inbar = step(0.12, fract(fx)) * step(fract(fx), 0.88);
    float top = 0.03 + band(floor(fx)) * 0.37;
    col = mix(col, pal(v_uv.y / 0.4), inbar * step(0.03, v_uv.y) * step(v_uv.y, top));

    // waveform around y = 0.7
    float wy = 0.70 + wave(v_uv.x) * 0.08;
    col = mix(col, pal(u_centroid), (1.0 - smoothstep(1.0, 3.0, abs(px.y - wy * u_res.y))) * 0.9);

    // onset lamps: bass, mid, treble
    vec2 lamp = vec2(60.0, u_res.y - 120.0);
    col = mix(col, vec3(1.0, 0.2, 0.2), box(px, lamp, lamp + 60.0) * (0.15 + 0.85 * u_pulse.x));
    lamp.x += 90.0;
    col = mix(col, vec3(0.2, 1.0, 0.3), box(px, lamp, lamp + 60.0) * (0.15 + 0.85 * u_pulse.y));
    lamp.x += 90.0;
    col = mix(col, vec3(0.3, 0.5, 1.0), box(px, lamp, lamp + 60.0) * (0.15 + 0.85 * u_pulse.z));

    gl_FragColor = vis_out(col);
}
