#version 450
#extension GL_GOOGLE_include_directive : require
// Lays the clouds, drawn with fewer pixels, over the scene.  Where the scene's distance
// jumps, takes the pixels that saw the same thing, so edges in front of a cloud stay sharp.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2D clouds;
layout(set = 1, binding = 0) uniform sampler2D depth;
#include "cloud.glsl"

// A soft mix, in which the four pixels whose steps begin at different places count the same wherever it is
// taken: nothing is left of their pattern.
float share(float d) { return max(2.0 - abs(d), 0.0); }

void main() {
    vec2 size = vec2(textureSize(clouds, 0)), at = v_uv * size - 0.5, base = floor(at), f = at - base;
    float here = ahead_of(textureLod(depth, v_uv, 0.0).r), total = 0.0;
    vec4 sum = vec4(0.0);
    for (int y = -1; y <= 2; y++) for (int x = -1; x <= 2; x++) {
        vec2 o = vec2(x, y), uv = (base + o + 0.5) / size;
        float gap = abs(ahead_of(textureLod(depth, uv, 0.0).r) / here - 1.0);
        float k = share(o.x - f.x) * share(o.y - f.y) * (gap > 0.1 ? 0.0005 : 1.0);
        sum += k * textureLod(clouds, uv, 0.0);
        total += k;
    }
    out_color = sum / total;
}
