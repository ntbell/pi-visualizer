// Copy a render target to the screen.
uniform sampler2D u_tex;

void main() {
    gl_FragColor = vis_out(texture2D(u_tex, v_uv).rgb);
}
