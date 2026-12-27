#version 450
// The part of the picture that flame.frag looks at.
layout(push_constant) uniform PC { vec4 at, along, box, lens, burn, target; } pc;

void main() {
    const int CORNER[6] = int[6](0, 1, 2, 2, 1, 3);
    int k = CORNER[gl_VertexIndex];
    vec2 at = mix(pc.box.xy, pc.box.zw, vec2(k & 1, k >> 1));
    gl_Position = vec4(at * pc.target.xy - 1.0, 0.0, 1.0);
}
