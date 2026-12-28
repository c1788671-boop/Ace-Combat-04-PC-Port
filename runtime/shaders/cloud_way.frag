#version 450
#extension GL_GOOGLE_include_directive : require
// How far one sees into the clouds, for all that is drawn after them.  One pixel for each of the game's.  Walks along its
// line of sight as cloud.frag does, but without light, and past everything solid as far as the farthest of them: so nothing
// jumps at the edge of what stands in front.  Keeps the five points that describe best how less and less is left of a thing the farther away it is.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_way;                  // see cloud_way.glsl
layout(set = 1, binding = 0) uniform sampler3D noise;   // r: billows, gba: finer and finer cells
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

// From where to where a line of sight is within the bounds of a cloud, in lengths of dir.
vec2 inside_of(int i, vec3 dir) {
    vec2 r = radius_of(i);
    vec3 scale = vec3(1.0 / r.x, 1.0 / r.x, 1.0 / r.y), a = dir * scale, b = -cloud.place[i].xyz * scale;
    float aa = dot(a, a), ab = dot(a, b), root = ab * ab - aa * (dot(b, b) - 1.0);
    if (root <= 0.0) return vec2(0.0);
    root = sqrt(root);
    return vec2(max((-ab - root) / aa, 0.0), (-ab + root) / aa);
}

void main() {
    vec2 xy = v_uv * pc.game.xy;
    vec3 dir = cloud.ahead.xyz + cloud.right.xyz * (xy.x - cloud.lens.z) / cloud.lens.x + cloud.down.xyz * (xy.y - cloud.lens.w) / cloud.lens.y;
    float stretch = length(dir), from = pc.game.z, end = 0.0;
    uint met = 0u;      // the clouds on this line of sight, a bit for each
    for (int i = 0; i < int(cloud.right.w); i++) {
        vec2 t = inside_of(i, dir);
        t.y = min(t.y, pc.game.z);
        if (t.x >= t.y) continue;
        met |= 1u << i;
        from = min(from, t.x);
        end = max(end, t.y);
    }
    float through = 1.0, now = 1.0, noted = -1.0;       // noted: up to where the points reach
    for (int k = 0; k < 600 && from < end && through > 0.015; k++) {
        // clouds overlap, so through all of them at once: with the steps of the smallest, and shorter ones close to the camera
        float to = end, most = 1e9;
        uint here = 0u;
        for (uint m = met; m != 0u; m &= m - 1u) {
            int i = findLSB(m);
            vec2 t = inside_of(i, dir);
            if (from >= t.y) met ^= 1u << i;
            else if (from < t.x) to = min(to, t.x);
            else {
                here |= 1u << i;
                most = min(most, 2.0 * radius_of(i).x / stretch);
            }
        }
        if (here != 0u) {       // else on to where the next one begins
            to = min(to, from + min(most, 35.0 / stretch + 4.0 * from) / cloud.ahead.w);
            float middle = 0.5 * (from + to), far = middle * stretch, thick = 0.0, seen = 0.0;
            float close = cloud.lit.w * (1.0 - smoothstep(120.0, 420.0, far));
            for (uint m = here; m != 0u; m &= m - 1u) {
                int i = findLSB(m);
                vec2 r = radius_of(i);
                vec3 p = dir * middle - cloud.place[i].xyz;
                float d = density(p, i, r, 1.0), solid = cloud.size[i].z;
                if (d <= 0.0) continue;
                if (close > 0.0) d *= mix(1.0, 0.25 + 8.0 * wisp(p, far), close);
                d *= (3.0 + 22.0 * solid) / (2.0 * r.x);
                thick += d;
                seen += d * smoothstep(0.0, 0.3, solid);
            }
            if (thick > 0.0) {
                if (noted < 0.0) { begin = from; at = vec4(from); left = vec4(1.0); }
                else if (from > noted) note(from, now);     // there was a gap up to here
                float more = through * exp(-thick * (to - from) * stretch);
                now -= (through - more) * seen / thick;
                through = more;
                note(to, now);
                noted = to;
            }
        }
        from = to;
    }
    if (noted < 0.0) { out_way = vec4(0.0); return; }
    vec4 hides = floor(255.0 * clamp((1.0 - left) / (through < 0.015 ? 1.0 - through : 1.0), 0.0, 1.0) + 0.5);
    hides.yzw -= hides.xyz;
    out_way = vec4(way_code(begin) + 4096.0 * way_code(at.x), way_code(at.y) + 4096.0 * way_code(at.z), way_code(at.w) + 4096.0 * hides.x,
                   hides.y + 256.0 * hides.z + 65536.0 * hides.w);
}
