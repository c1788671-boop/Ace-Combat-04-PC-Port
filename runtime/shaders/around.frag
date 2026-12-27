#version 450
#extension GL_GOOGLE_include_directive : require
// How bright the scene is around each place, for light.frag: a pixel here is a square of 8 of the game's.
// What is near must not count as surroundings of what lies far behind it, so each square is summed up eight
// times: without what is nearer than 2 km, 750 m, 280 m, 100 m, 37 m, 14 m and 5 m, and with all.  light.frag
// blends each sum with the next, so seven pictures lie side by side, and a pixel holds two that follow each
// other: the brightness of what counts (r, b), and how much of the square that is (g, a).
layout(location = 0) out vec4 out_sum;
layout(set = 0, binding = 0) uniform sampler2D scene;   // with smaller and smaller copies as its levels
layout(set = 1, binding = 0) uniform sampler2D depth;
#include "sea.glsl"

const int STEPS = 7;            // as in light.frag and ps2_video.c

void main() {
    int fine = int(sea.view.z), many = 2 * fine;
    ivec2 size = textureSize(depth, 0), at = ivec2(gl_FragCoord.xy);
    int wide = (size.x / fine + 31) / 32 * 4, n = at.x / wide;
    at.x -= n * wide;
    vec2 pixel = 1.0 / vec2(size), nearer = 1e-4 * exp(vec2(n, n + 1));
    if (n == STEPS - 1) nearer.y = 1e9;
    vec4 sum = vec4(0.0);
    for (int y = 0; y < many; y++)
        for (int x = 0; x < many; x++) {        // blocks of 4 x 4 pixels: one counts if nothing near is in its middle
            vec2 uv = (vec2(at * many + ivec2(x, y)) * 4.0 + 2.0) * pixel;
            vec4 z = textureGather(depth, uv);
            vec2 counts = step(nearness(max(max(z.x, z.y), max(z.z, z.w))), nearer);
            float bright = dot(textureLod(scene, uv, 2.0).rgb, vec3(0.2126, 0.7152, 0.0722));
            sum += vec4(counts.x * bright, counts.x, counts.y * bright, counts.y);
        }
    out_sum = sum / float(many * many);
}
