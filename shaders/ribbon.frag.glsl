varying float v_edge;
uniform vec3 u_color;
uniform float u_alpha;
uniform float u_soft;       // 0 = crisp core, 1 = soft glow falloff

void main() {
    float d = abs(v_edge);
    float a = mix(1.0 - smoothstep(0.7, 1.0, d), pow(1.0 - d, 2.0), u_soft);
    gl_FragColor = vec4(u_color * u_bright, a * u_alpha);
}
