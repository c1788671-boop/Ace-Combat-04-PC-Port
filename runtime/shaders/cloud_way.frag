#version 450
#extension GL_GOOGLE_include_directive : require
// How far one sees into the clouds, for all that is drawn after them.  One pixel for each of the game's.  Walks along its
// line of sight as cloud.frag does, but without light, and past everything solid as far as the farthest of them: so nothing
// jumps at the edge of what stands in front.  Keeps the five points that describe best how less and less is left of a thing the farther away it is.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_way;                  // see cloud_way.glsl
layout(set = 1, binding = 0) uniform sampler3D noise;
layout(set = 3, binding = 0) uniform sampler2D map;
layout(push_constant) uniform PC { vec4 game; } pc;     // xy: size of the picture in the game's pixels, z: metres to go
#include "cloud_body.glsl"
#include "cloud_way.glsl"

float begin;        // how far ahead the first of them is
vec4 at, left;      // the others, and what is left there

// Takes in one more.  Of all but the first and the new one, that one goes which the line misses least.
void note(float far, float now) {
    vec4 x0 = vec4(begin, at.xyz), x2 = vec4(at.yzw, far), y0 = vec4(1.0, left.xyz), y2 = vec4(left.yzw, now);
    vec4 miss = abs((at - x0) * (y2 - y0) - (left - y0) * (x2 - x0));
    bool x = miss.x <= min(miss.y, min(miss.z, miss.w)), y = x || miss.y <= min(miss.z, miss.w), z = y || miss.z <= miss.w;
    at = mix(at, x2, bvec4(x, y, z, true));
    left = mix(left, y2, bvec4(x, y, z, true));
}

void main() {
    vec2 xy = v_uv * pc.game.xy;
    vec3 dir = cloud.ahead.xyz + cloud.right.xyz * (xy.x - cloud.lens.z) / cloud.lens.x + cloud.down.xyz * (xy.y - cloud.lens.w) / cloud.lens.y;
    float stretch = length(dir);
    vec3 way = dir / stretch;
    vec2 t = layer_on(way, pc.game.z * stretch);
    float through = 1.0, noted = -1.0, from = t.x;      // noted: up to where the points reach
    int near = 0;                                       // steps until there may be no cloud any more
    for (int k = 0; k < 900 && from < t.y && through > 0.015; k++) {
        float part = stride(from), far = from + 0.5 * float(LEAP) * part;
        if (near == 0 && within(way.z * far - cloud.layer.x, cover(way * far, float(LEAP) * part)) < -0.1) { from += float(LEAP) * part; continue; }
        near = near == 0 ? LEAP - 1 : near - 1;
        part = min(part, t.y - from);
        far = from + 0.5 * part;
        float to = from + part;
        vec3 p = way * far;
        float d = density(p, detail(far), part);
        if (d > 0.0) {
            if (noted < 0.0) { begin = from / stretch; at = vec4(begin); left = vec4(1.0); }
            else if (from > noted) note(from / stretch, through);       // there was a gap up to here
            through *= exp(-d * THICK * part);
            note(to / stretch, through);
            noted = to;
        }
        from = to;
    }
    if (noted < 0.0) { out_way = vec4(0.0); return; }
    vec4 hides = floor(255.0 * clamp((1.0 - left) / (through < 0.015 ? 1.0 - through : 1.0), 0.0, 1.0) + 0.5);
    hides.yzw -= hides.xyz;
    out_way = vec4(way_code(begin) + 4096.0 * way_code(at.x), way_code(at.y) + 4096.0 * way_code(at.z), way_code(at.w) + 4096.0 * hides.x,
                   hides.y + 256.0 * hides.z + 65536.0 * hides.w);
}
