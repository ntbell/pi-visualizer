// Feedback tunnel, offscreen pass: the previous frame zoomed, spun and warped,
// faded, plus a fresh spectrum ring injected at the center.
uniform sampler2D u_prev;
uniform float u_zoom, u_spin, u_warp, u_trail, u_ring;

void main() {
    vec2 aspect = u_res / min(u_res.x, u_res.y);
    vec2 p = (v_uv - 0.5) * aspect;
    float s = sin(u_spin), c = cos(u_spin);
    vec2 q = mat2(c, s, -s, c) * p / u_zoom;
    q += u_warp * vec2(sin(q.y * 9.0 + u_time * 2.3), cos(q.x * 9.0 - u_time * 1.7)) * 0.012;
    vec3 prev = texture2D(u_prev, q / aspect + 0.5).rgb * u_trail;

    float r = length(p);
    float a = atan(p.x, p.y);
    float t = abs(fract(a / TAU + 0.5) - 0.5) * 2.0;
    float b = band_at(t);
    float ring = u_ring * (0.8 + 0.4 * u_group.x);
    float w = 0.004 + 0.02 * b;
    float inj = (1.0 - smoothstep(0.0, w, abs(r - ring - b * 0.06))) * (0.25 + b);
    vec3 col = prev + pal(t) * inj;
    col += pal(u_centroid) * (1.0 - smoothstep(0.0, ring * 0.6, r)) * u_pulse.x * 0.5;
    gl_FragColor = vec4(min(col, vec3(1.0)), 1.0);
}
