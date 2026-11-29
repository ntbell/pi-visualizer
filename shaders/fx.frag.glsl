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
uniform float u_leak, u_color, u_tint, u_frame;
uniform vec2 u_shake;
uniform vec4 u_protect;      // x0, y0, x1, y1 in v_uv space (y up)
uniform float u_protect_on;

const vec3 LUM = vec3(0.299, 0.587, 0.114);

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

// 1 inside the protect rectangle (feathered edge), 0 elsewhere.
float protect_mask() {
    if (u_protect_on < 0.5) return 0.0;
    vec2 f = vec2(0.03, 0.03 * u_res.x / u_res.y);
    float mx = smoothstep(u_protect.x - f.x, u_protect.x + f.x, v_uv.x)
             * (1.0 - smoothstep(u_protect.z - f.x, u_protect.z + f.x, v_uv.x));
    float my = smoothstep(u_protect.y - f.y, u_protect.y + f.y, v_uv.y)
             * (1.0 - smoothstep(u_protect.w - f.y, u_protect.w + f.y, v_uv.y));
    return mx * my;
}

void main() {
    vec2 uv = v_uv;
    vec2 aspect = vec2(u_res.x / u_res.y, 1.0);
    float keep = 1.0 - protect_mask();      // distorting effects fade out over faces

    if (u_kaleido > 0.0) {
        vec2 p = (uv - 0.5) * aspect;
        float r = length(p);
        float seg = TAU / 6.0;
        float a = mod(atan(p.y, p.x) + u_kangle, seg);
        a = abs(a - seg * 0.5);
        uv = mix(uv, r * vec2(cos(a), sin(a)) / aspect + 0.5, keep);
    }
    uv = (uv - 0.5) / (1.0 + u_zoom * 0.25) + 0.5 + u_shake * keep;
    if (u_displace > 0.0)
        uv.x += band_at(v_uv.y) * u_displace * 0.06 * sin(v_uv.y * 40.0 + u_time * 3.0) * keep;
    if (u_glitch > 0.0) {
        float sl = floor(v_uv.y * 24.0);
        if (hash(sl * 7.13 + u_seed) < u_glitch * 0.6)
            uv.x += (hash(sl * 3.7 + u_seed) - 0.5) * 0.25 * u_glitch * keep;
    }

    vec3 col;
    float rgb = u_rgb * keep;
    if (rgb > 0.001) {
        vec2 o = vec2(rgb * 0.015, 0.0);
        col = vec3(src(uv + o).r, src(uv).g, src(uv - o).b);
    } else {
        col = src(uv);
    }

    float edge = u_edge * keep;
    if (edge > 0.001) {
        vec2 px = 1.5 / u_res;
        float l = dot(col, LUM);
        float lx = dot(src(uv + vec2(px.x, 0.0)), LUM);
        float ly = dot(src(uv + vec2(0.0, px.y)), LUM);
        float e = clamp(length(vec2(lx - l, ly - l)) * 8.0, 0.0, 1.0);
        col += pal(fract(v_uv.y * 0.5 + u_time * 0.05)) * e * edge * 2.0;
    }
    if (u_hue != 0.0)
        col = hue_rotate(col, u_hue * TAU);

    // Color glow: saturation follows the driver; a steady warm/cool tint follows the music's brightness.
    if (u_tint > 0.0) {
        float l = dot(col, LUM);
        col = mix(vec3(l), col, 1.0 + u_color * 0.8);
        vec3 tint = mix(vec3(1.07, 1.0, 0.9), vec3(0.92, 0.99, 1.08), u_centroid);
        col = clamp(col * mix(vec3(1.0), tint, u_tint), 0.0, 1.0);
    }

    // Light leaks: two soft glows drifting near opposite corners, screen-blended.
    if (u_leak > 0.0) {
        vec2 c1 = vec2(0.05 + 0.12 * sin(u_time * 0.07), 0.95 + 0.08 * cos(u_time * 0.05));
        vec2 c2 = vec2(0.95 + 0.08 * cos(u_time * 0.06), 0.05 + 0.12 * sin(u_time * 0.045));
        float d1 = length((v_uv - c1) * aspect), d2 = length((v_uv - c2) * aspect);
        vec3 leak = pal(fract(0.2 + u_centroid * 0.5)) * exp(-d1 * d1 * 2.2)
                  + pal(fract(0.7 + u_centroid * 0.3)) * exp(-d2 * d2 * 2.8) * 0.8;
        leak = clamp(leak * u_leak, 0.0, 1.0);
        col = 1.0 - (1.0 - col) * (1.0 - leak);
    }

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

    // Spectrum frame: bars grow inward from all four edges; bass mid-edge, treble at the corners.
    if (u_frame > 0.0) {
        vec2 px = v_uv * u_res;
        float m = min(u_res.x, u_res.y);
        float dh = min(px.y, u_res.y - px.y), dv = min(px.x, u_res.x - px.x);
        float horiz = step(dh, dv);
        float d = min(dh, dv) / m;
        float along = mix(abs(v_uv.y - 0.5), abs(v_uv.x - 0.5), horiz) * 2.0;
        float fx = along * u_nbands;
        float lvl = band(min(floor(fx), u_nbands - 1.0));
        float gap = step(0.25, fract(fx)) * step(fract(fx), 0.75);
        float depth = lvl * 0.04 * (0.4 + u_frame);
        float on = step(d, depth) * gap;
        float glow = exp(-max(d - depth, 0.0) * 50.0) * gap * lvl;
        col = mix(col, pal(0.1 + along * 0.8), on * 0.9);
        col += pal(along) * glow * u_frame * 0.4;
    }
    gl_FragColor = vis_out(col);
}
