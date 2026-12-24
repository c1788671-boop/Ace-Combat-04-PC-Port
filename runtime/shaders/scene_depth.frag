#version 450
// A copy of the scene's depth that smoke and fire can read while they are drawn.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out float out_depth;
layout(set = 0, binding = 0) uniform sampler2D depth;
void main() { out_depth = textureLod(depth, v_uv, 0.0).r; }
