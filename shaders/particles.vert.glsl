attribute vec2 a_pos;        // area coordinates 0..1
attribute vec4 a_attr1;      // rgba
attribute float a_attr2;     // size in pixels
uniform vec4 u_xm;
uniform vec2 u_xt;
varying vec4 v_color;
varying vec2 v_uv;

void main() {
    v_uv = a_pos;
    v_color = a_attr1;
    gl_PointSize = a_attr2;
    gl_Position = vec4(mat2(u_xm.xy, u_xm.zw) * a_pos + u_xt, 0.0, 1.0);
}
