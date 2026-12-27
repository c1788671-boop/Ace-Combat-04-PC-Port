#version 450
#extension GL_GOOGLE_include_directive : require
// Smoke, oil and sparks of a wreck (ps2_wreck.c): the part of the picture that one of them is seen in, and what the
// clouds before it leave of it.
layout(location = 0) in vec3 in_a;
layout(location = 1) in vec3 in_b;
layout(location = 2) in vec2 in_round;
layout(location = 3) in vec3 in_state;
layout(location = 4) in uvec2 in_what;
layout(location = 0) flat out vec3 v_a;         // seen from the camera, in metres: right, down, ahead
layout(location = 1) flat out vec3 v_b;
layout(location = 2) flat out vec2 v_round;     // smoke and flames: how wide, how much of that is there
layout(location = 3) flat out vec3 v_state;     // heat, how solid, seconds; links of strands: see ps2_wreck_puff
layout(location = 4) flat out uvec2 v_what;     // a number of its own, kind
layout(location = 5) flat out float v_left;     // how much of it the clouds let through
layout(set = 4, binding = 1) uniform sampler3D noise;
layout(push_constant) uniform PC {
    vec4 target;    // 2 / size of the target, its pixels for one of the game's
    vec4 lens;      // focal lengths, middle of the picture
    vec4 right, down, ahead;    // the picture's axes in the world; right.w: 1 with clouds
    vec4 sun;       // direction to the sun: right, down, ahead
} pc;
#define CLOUD_SET 4
#include "cloud_body.glsl"

// Where p is in the picture, in pixels that are as wide as they are high, and how much of it r covers there.
vec3 place(vec3 p, float r) {
    vec2 to = p.xy / p.z;
    return vec3(to * pc.lens.y, r / max(p.z - r, 0.5 * p.z) * sqrt(1.0 + dot(to, to)) * pc.lens.y);     // towards the edge of the picture things get wider
}

// How much of something at this place, seen from the camera in metres, clouds let through: as cloud.frag finds it for
// all that is behind them, but only as far as there.
float left_by_clouds(vec3 p) {
    const float STEPS = 16.0;
    vec3 way = pc.right.xyz * p.x + pc.down.xyz * p.y + pc.ahead.xyz * p.z;
    float far = length(way), through = 1.0, veil = 0.0;
    for (int i = 0; i < int(cloud.right.w) && through > 0.015; i++) {
        vec2 r = radius_of(i);
        vec3 scale = vec3(1.0 / r.x, 1.0 / r.x, 1.0 / r.y), middle = cloud.place[i].xyz, a = way * scale, b = -middle * scale;
        float aa = dot(a, a), ab = dot(a, b), root = ab * ab - aa * (dot(b, b) - 1.0);
        if (root <= 0.0) continue;
        root = sqrt(root);
        float t0 = max((-ab - root) / aa, 0.0), t1 = min((-ab + root) / aa, 1.0);
        if (t1 <= t0) continue;
        float solid = cloud.size[i].z, faint = smoothstep(0.0, 0.3, solid), thick = (3.0 + 22.0 * solid) / (2.0 * r.x);
        float bend = t0 <= 0.0 ? 2.0 + cloud.lit.w : 1.0, last = 0.0;
        for (float k = 0.0; k < STEPS && through > 0.015; k++) {
            float t = mix(t0, t1, pow((k + 0.5) / STEPS, bend)), next = pow((k + 1.0) / STEPS, bend), part = (next - last) * (t1 - t0) * far;
            vec3 at = way * t - middle;
            float d = density(at, i, r, 1.0), close = cloud.lit.w * (1.0 - smoothstep(120.0, 420.0, t * far));
            last = next;
            if (d <= 0.0) continue;
            if (close > 0.0) d *= mix(1.0, 0.25 + 8.0 * wisp(at, t * far), close);
            float left = exp(-d * thick * part);
            veil += through * (1.0 - left) * (1.0 - faint * exp(-t * far / 17000.0));      // the haze between here and there
            through *= left;
        }
    }
    return through + veil;
}

void main() {
    const int CORNER[6] = int[6](0, 1, 2, 2, 1, 3);
    const float NEAR = 0.3;
    int k = CORNER[gl_VertexIndex];
    vec2 corner = vec2(k & 1, k >> 1) * 2.0 - 1.0;
    v_a = in_a;
    v_b = in_b;
    v_round = in_round;
    v_state = in_state;
    v_what = in_what;
    v_left = pc.right.w > 0.0 ? left_by_clouds(in_what.y == 0u || in_what.y == 6u ? in_a : 0.5 * (in_a + in_b)) : 1.0;
    if (v_left < 0.01) { gl_Position = vec4(-2.0, -2.0, 0.0, 1.0); return; }
    vec3 from = in_a, to = in_b;
    float ra = in_round.x, rb = in_round.y, margin = 1.5 / pc.target.z;
    if (in_what.y == 0u || in_what.y == 4u) {   // smoke and flames are never thinner than two pixels: far away a trail would fall into dashes
        float least = (in_what.y == 0u ? in_a.z : 0.5 * (in_a.z + in_b.z)) / (pc.lens.y * pc.target.z);
        ra = rb = max(ra, least);
        v_round = vec2(ra, in_round.x / ra);    // for that they let through more
    }
    if (in_what.y == 0u) {                      // a round body drawn out along b is inside of this capsule
        v_b = in_b * max(ra / max(length(in_b), 1e-4), 1.0);
        vec3 along = v_b * max(1.0 - ra / length(v_b), 0.0);
        from = in_a - along;
        to = in_a + along;
        margin = 0.0;
    }
    if (min(from.z - ra, to.z - rb) < NEAR) {
        if (in_what.y == 0u && max(from.z + ra, to.z + rb) > NEAR) { gl_Position = vec4(corner, 0.0, 1.0); return; }
        if (max(from.z, to.z) <= NEAR) { gl_Position = vec4(-2.0, -2.0, 0.0, 1.0); return; }
        if (from.z < NEAR) from = mix(to, from, (to.z - NEAR) / (to.z - from.z));
        if (to.z < NEAR) to = mix(from, to, (from.z - NEAR) / (from.z - to.z));
    }
    precise vec3 a = place(from, ra), b = place(to, rb);
    vec2 d = b.xy - a.xy;
    a.z += margin;
    b.z += margin;
    float len = length(d);
    vec2 way = len > 1e-3 ? d / len : vec2(1.0, 0.0);
    precise vec2 at = (corner.x < 0.0 ? a.xy - way * a.z : b.xy + way * b.z) + vec2(-way.y, way.x) * corner.y * max(a.z, b.z);
    if (in_what.y == 5u) {                      // the next link of a strand begins just where this one ends
        vec3 end = corner.x < 0.0 ? a : b;
        vec2 across = corner.x < 0.0 ? in_state.xy : vec2(in_state.z, uintBitsToFloat(in_what.x));
        if (across != vec2(0.0)) at = end.xy + across * (corner.y * end.z);
    }
    at = vec2(at.x * pc.lens.x / pc.lens.y, at.y) + pc.lens.zw;
    gl_Position = vec4(at * pc.target.xy - 1.0, 0.0, 1.0);
}
