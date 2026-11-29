// Thick anti-aliased lines: a_pos is the vertex in area coordinates (0..1),
// a_attr1 is -1..1 across the line for edge softness.
attribute vec2 a_pos;
attribute float a_attr1;
uniform vec4 u_xm;
uniform vec2 u_xt;
varying vec2 v_uv;
varying float v_edge;

void main() {
    v_uv = a_pos;
    v_edge = a_attr1;
    gl_Position = vec4(mat2(u_xm.xy, u_xm.zw) * a_pos + u_xt, 0.0, 1.0);
}
