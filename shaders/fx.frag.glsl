// Effect stack for Video FX, Image FX and Slideshow FX, merged into one pass.
// Each u_* amount is 0 when the effect is off (computed on the CPU from its
// strength and driver). Built twice: plain 2D textures, and SRC_EXTERNAL for
// the Pi's zero-copy video frames.
#ifdef SRC_EXTERNAL
uniform samplerExternalOES u_src;
uniform samplerExternalOES u_src2;
#else
uniform sampler2D u_src;
uniform sampler2D u_src2;
#endif
uniform vec4 u_fit;          // area uv -> source uv: scale.xy, offset.zw
uniform vec4 u_fit2;
uniform float u_mix;         // 0 = only source 1, 1 = only source 2
uniform float u_trans;       // 0 fade, 1 zoom, 2 glitch
uniform float u_zoom, u_rgb, u_glitch, u_kaleido, u_kangle, u_displace;
uniform float u_vignette, u_edge, u_hue, u_overlay, u_seed;
uniform vec2 u_shake;

vec3 tap1(vec2 uv) {
    vec2 a = uv * u_fit.xy + u_fit.zw;
    a.y = 1.0 - a.y;                       // images and video are stored top row first
    float inside = step(0.0, a.x) * step(a.x, 1.0) * step(0.0, a.y) * step(a.y, 1.0);
    return texture2D(u_src, a).rgb * inside;
}

vec3 tap2(vec2 uv) {
    vec2 a = uv * u_fit2.xy + u_fit2.zw;
    a.y = 1.0 - a.y;
    float inside = step(0.0, a.x) * step(a.x, 1.0) * step(0.0, a.y) * step(a.y, 1.0);
    return texture2D(u_src2, a).rgb * inside;
}

vec3 src(vec2 uv) {
    if (u_mix <= 0.0) return tap1(uv);
    if (u_trans == 1.0) {
        vec2 z = (uv - 0.5) / (1.0 + u_mix * 0.6) + 0.5;
        return mix(tap1(z), tap2(uv), u_mix);
    }
    if (u_trans == 2.0) {
        float sl = floor(uv.y * 18.0);
        float r = hash(sl * 1.7 + floor(u_mix * 12.0));
        vec2 o = vec2((hash(sl) - 0.5) * 0.06 * (1.0 - u_mix), 0.0);
        return r < u_mix ? tap2(uv + o) : tap1(uv - o);
    }
    return mix(tap1(uv), tap2(uv), u_mix);
}

vec3 hue_rotate(vec3 c, float a) {
    const mat3 toYIQ = mat3(0.299, 0.596, 0.211, 0.587, -0.274, -0.523, 0.114, -0.322, 0.312);
    const mat3 toRGB = mat3(1.0, 1.0, 1.0, 0.956, -0.272, -1.106, 0.621, -0.647, 1.703);
    vec3 yiq = toYIQ * c;
    float h = atan(yiq.z, yiq.y) + a;
    float chroma = length(yiq.yz);
    yiq.yz = chroma * vec2(cos(h), sin(h));
    return toRGB * yiq;
}

void main() {
    vec2 uv = v_uv;
    vec2 aspect = vec2(u_res.x / u_res.y, 1.0);

    if (u_kaleido > 0.0) {
        vec2 p = (uv - 0.5) * aspect;
        float r = length(p);
        float seg = TAU / 6.0;
        float a = mod(atan(p.y, p.x) + u_kangle, seg);
        a = abs(a - seg * 0.5);
        uv = r * vec2(cos(a), sin(a)) / aspect + 0.5;
    }
    uv = (uv - 0.5) / (1.0 + u_zoom * 0.25) + 0.5 + u_shake;
    if (u_displace > 0.0)
        uv.x += band_at(v_uv.y) * u_displace * 0.06 * sin(v_uv.y * 40.0 + u_time * 3.0);
    if (u_glitch > 0.0) {
        float sl = floor(v_uv.y * 24.0);
        if (hash(sl * 7.13 + u_seed) < u_glitch * 0.6)
            uv.x += (hash(sl * 3.7 + u_seed) - 0.5) * 0.25 * u_glitch;
    }

    vec3 col;
    if (u_rgb > 0.001) {
        vec2 o = vec2(u_rgb * 0.015, 0.0);
        col = vec3(src(uv + o).r, src(uv).g, src(uv - o).b);
    } else {
        col = src(uv);
    }

    if (u_edge > 0.001) {
        const vec3 LUM = vec3(0.299, 0.587, 0.114);
        vec2 px = 1.5 / u_res;
        float l = dot(col, LUM);
        float lx = dot(src(uv + vec2(px.x, 0.0)), LUM);
        float ly = dot(src(uv + vec2(0.0, px.y)), LUM);
        float e = clamp(length(vec2(lx - l, ly - l)) * 8.0, 0.0, 1.0);
        col += pal(fract(v_uv.y * 0.5 + u_time * 0.05)) * e * u_edge * 2.0;
    }
    if (u_hue != 0.0)
        col = hue_rotate(col, u_hue * TAU);
    if (u_vignette > 0.0) {
        float d = length(v_uv - 0.5) * 1.414;
        col *= 1.0 - smoothstep(0.35, 1.05, d) * u_vignette;
    }
    if (u_overlay > 0.0) {
        float fx = v_uv.x * u_nbands;
        float b = band(floor(fx));
        float on = step(v_uv.y, b * 0.28) * step(0.15, fract(fx)) * step(fract(fx), 0.85);
        col = mix(col, pal(v_uv.y / 0.28), on * u_overlay);
    }
    gl_FragColor = vis_out(col);
}
