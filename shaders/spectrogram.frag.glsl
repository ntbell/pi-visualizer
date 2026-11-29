// Spectrogram: history texture with one row per time step (ring buffer).
uniform sampler2D u_hist;   // 128 x 256, rows wrap
uniform float u_head;       // texture row of the newest data, normalized
uniform float u_dir;        // 0 = newest at top scrolling down, 1 = newest at right scrolling left
uniform float u_contrast;

void main() {
    float along = u_dir == 0.0 ? 1.0 - v_uv.y : 1.0 - v_uv.x;   // 0 newest .. 1 oldest
    float across = u_dir == 0.0 ? v_uv.x : v_uv.y;
    float row = u_head - along * (255.0 / 256.0);
    float x = (across * (u_nbands - 1.0) + 0.5) / BAND_TEX_W;
    float v = pow(texture2D(u_hist, vec2(x, row)).r, u_contrast);
    gl_FragColor = vis_out(pal(v) * smoothstep(0.0, 0.08, v));
}
