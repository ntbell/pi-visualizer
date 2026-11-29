// One line of 8x8 bitmap text. Color follows the spectral centroid; it
// brightens on bass beats.
uniform sampler2D u_font;   // 1024 x 8: 128 glyphs side by side
uniform sampler2D u_text;   // 128 x 1: character codes
uniform float u_len;

void main() {
    float cx = v_uv.x * u_len;
    float ci = floor(cx);
    float code = floor(texture2D(u_text, vec2((ci + 0.5) / 128.0, 0.5)).r * 255.0 + 0.5);
    vec2 g = vec2(fract(cx), 1.0 - v_uv.y);
    float px = floor(g.x * 8.0), py = floor(g.y * 8.0);
    float on = texture2D(u_font, vec2((code * 8.0 + px + 0.5) / 1024.0, (py + 0.5) / 8.0)).r;
    vec3 c = mix(vec3(1.0), pal(u_centroid), 0.45) * (0.85 + 0.35 * u_pulse.x);
    gl_FragColor = vec4(c * u_bright, on * 0.92);
}
