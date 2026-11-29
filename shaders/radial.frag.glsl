// Radial ring: spikes around a circle, one per band, mirrored left/right with
// bass at the top. The ring breathes with bass; spin comes from the mids (CPU).
uniform float u_radius, u_length, u_gap, u_angle, u_pulse_amt;

void main() {
    vec2 p = (v_uv - 0.5) * u_res / min(u_res.x, u_res.y);
    float r = length(p);
    float a = atan(p.x, p.y) + u_angle;               // 0 at the top
    float t = abs(fract(a / TAU + 0.5) - 0.5) * 2.0;  // 0 at top .. 1 at bottom, mirrored
    float n = u_nbands;
    float fx = t * n;
    float i = min(floor(fx), n - 1.0);
    float f = fract(fx);
    float inspike = step(u_gap * 0.5, f) * step(f, 1.0 - u_gap * 0.5);

    float base = u_radius * (1.0 + u_pulse_amt * (0.3 * u_group.x + 0.12 * u_pulse.x));
    float len = band(i) * u_length;
    float spike = inspike * step(base, r) * step(r, base + len);
    float along = (r - base) / max(len, 0.001);
    vec3 c = pal(i / max(n - 1.0, 1.0)) * spike * (0.55 + 0.45 * along);

    float disc = (1.0 - smoothstep(base - 0.01, base, r)) * (0.05 + 0.3 * u_pulse.x * u_pulse_amt);
    c += pal(u_centroid) * disc;
    c += pal(u_centroid) * (1.0 - smoothstep(0.0, 0.004, abs(r - base))) * (0.5 + 0.5 * u_group.x);
    gl_FragColor = vis_out(c);
}
