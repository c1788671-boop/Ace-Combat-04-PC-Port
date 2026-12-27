#version 450
#extension GL_GOOGLE_include_directive : require
// Contact shadows on the solid scene.  They are laid over it before clouds, smoke and fire are drawn,
// which have none.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;        // the scene is multiplied by it
layout(set = 1, binding = 0) uniform sampler2D depth;
layout(push_constant) uniform PC {
    vec4 area;      // as in light.frag
    float clouded, left, margin, shaded;
} pc;
#include "sea.glsl"
#include "contact.glsl"

void main() {
    float z = textureLod(depth, v_uv, 0.0).r;
    out_color = vec4(vec3(of_four(z > SKY ? contact_shade(v_uv, z) : 1.0)), 1.0);
}
