// Seven meters, one per frequency range (sub .. brilliance), 4 + 3 grid.
// Style 0: analog needles. Style 1: LED columns.
uniform float u_v[7];       // needle / column level 0..1
uniform float u_p[7];       // peak hold 0..1
uniform float u_style;

float seg(vec2 p, vec2 a, vec2 b, float w) {
    vec2 pa = p - a, ba = b - a;
    float h = clamp(dot(pa, ba) / dot(ba, ba), 0.0, 1.0);
    return 1.0 - smoothstep(w * 0.5, w, length(pa - ba * h));
}

void main() {
    // Grid: 4 meters on the top row, 3 centered on the bottom row.
    float top = step(0.5, v_uv.y);
    float per = mix(3.0, 4.0, top);
    float x = (v_uv.x - (1.0 - top) * 0.125) * per;     // bottom row offset by half a cell
    float inrow = step(0.0, x) * step(x, per);
    float ci = clamp(floor(x), 0.0, per - 1.0) + (1.0 - top) * 4.0;
    float v = 0.0, pk = 0.0;
    for (int i = 0; i < 7; i++) {
        if (float(i) == ci) { v = u_v[i]; pk = u_p[i]; }
    }
    vec2 cell = vec2(fract(x), fract(v_uv.y * 2.0));
    float cw = u_res.x / 4.0, chh = u_res.y * 0.5;
    vec2 q = (cell - vec2(0.5, 0.0)) * vec2(cw, chh) / chh;   // y 0..1 in cell height, x centered
    float w = cw / chh;
    vec3 tint = pal(ci / 6.0);
    vec3 col = vec3(0.0);

    if (u_style == 0.0) {
        float R = min(w * 0.42, 0.62);
        vec2 piv = vec2(0.0, 0.22);
        vec2 d = q - piv;
        float r = length(d);
        float ang = atan(d.x, d.y);             // 0 straight up
        float span = 0.9;                        // +-0.9 rad
        float onarc = step(abs(ang), span);
        col += tint * 0.10 * step(r, R * 1.12) * step(-R * 0.15, d.y);
        float arc = onarc * (1.0 - smoothstep(0.0, R * 0.02, abs(r - R)));
        float tick = onarc * step(abs(fract((ang + span) / (2.0 * span) * 10.0 + 0.5) - 0.5), 0.06)
                   * step(R * 0.9, r) * step(r, R);
        float red = step(span * 0.7, ang);
        col += mix(vec3(0.8), vec3(1.0, 0.25, 0.2), red) * max(arc, tick);
        float a = mix(-span, span, v);
        vec2 tip = piv + R * 1.02 * vec2(sin(a), cos(a));
        col += mix(tint, vec3(1.0), 0.5) * seg(q, piv, tip, R * 0.025);
        float pa = mix(-span, span, pk);
        col += vec3(1.0, 0.9, 0.5) * (1.0 - smoothstep(R * 0.02, R * 0.04, length(q - (piv + R * vec2(sin(pa), cos(pa))))));
        col += tint * (1.0 - smoothstep(R * 0.04, R * 0.06, r));
        col += tint * (0.15 + 0.85 * v) * 0.6 * (1.0 - smoothstep(0.0, R * 0.05, abs(d.y + R * 0.12))) * step(abs(d.x), R * 0.6);
    } else {
        float xx = abs(q.x) / w;                 // 0 center .. 0.5 edge
        float inside = step(xx, 0.18);
        float y = (cell.y - 0.08) / 0.84;
        float leds = 20.0;
        float li = floor(y * leds);
        float gapy = step(0.2, fract(y * leds));
        float lit = step(li / leds, v - 0.001);
        float peak = step(abs(li - floor(pk * leds)), 0.5) * step(0.02, pk);
        vec3 lc = pal(li / leds);
        float on = inside * gapy * step(0.0, y) * step(y, 1.0);
        col = lc * on * (0.08 + 0.92 * max(lit, peak));
    }
    gl_FragColor = vis_out(col * inrow);
}
