// Shared vertex shader. a_pos is 0..1 across the drawn rectangle; u_xm/u_xt
// map it to clip space, which is where rotation, flips and the visualizer area
// are applied (free, no extra pass). v_uv stays 0..1 in the mode's own frame.
attribute vec2 a_pos;
uniform vec4 u_xm;   // 2x2 matrix, column-major: (m00, m10, m01, m11)
uniform vec2 u_xt;
varying vec2 v_uv;

void main() {
    v_uv = a_pos;
    gl_Position = vec4(mat2(u_xm.xy, u_xm.zw) * a_pos + u_xt, 0.0, 1.0);
}
