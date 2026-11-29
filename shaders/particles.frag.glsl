varying vec4 v_color;

void main() {
    vec2 d = gl_PointCoord - 0.5;
    float a = 1.0 - smoothstep(0.15, 0.5, length(d));
    gl_FragColor = vec4(v_color.rgb * u_bright, v_color.a * a);
}
