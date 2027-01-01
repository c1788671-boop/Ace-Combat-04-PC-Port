#version 450
// Room for trees above each triangle of the game's ground: walls around it, and the ground itself or a roof on them.  See trees.frag.
layout(location = 0) in vec3 in_pos[3];
layout(location = 3) in vec4 in_color[3];
layout(location = 6) in vec3 in_stq[3];

layout(location = 0) out vec4 v_color;
layout(location = 1) out vec2 v_dot;            // where in its picture the ground below is looked up
layout(location = 2) out vec3 v_in;             // how far that is from each side: 0 there, 1 in the corner across
layout(location = 3) out vec3 v_at;             // metres to the right, down and ahead of the camera
layout(location = 4) out float v_high;          // metres above the ground
layout(location = 5) flat out vec3 v_side[2];   // by how much v_in.y and v_in.z grow with each metre
layout(location = 7) flat out vec4 v_dots;      // how many dots it is to the second corner and to the third,
layout(location = 8) flat out vec2 v_up;        // and how many metres up
layout(location = 9) flat out vec3 v_least;     // up to where trees count, as in_least in ground.glsl
layout(location = 10) flat out int v_way_out;   // 0: one looks in here; else out, through the side across from this corner, 1 to 3
layout(location = 11) flat out vec3 v_from;     // and as far as they reach, as in_from
layout(location = 12) flat out vec3 v_most;     // as in_most: and not far beyond its corners, or one as thin as a needle would have trees wherever it points

layout(push_constant) uniform PC {
    vec2 inv_size, tex_size, img_size;
    float scale, high;      // high: metres the highest trees have
    vec4 lens, rise;        // as sea.ray and sea.rise
    vec2 depth;             // as sea.depth
    float last;             // metres a pixel covers where the last ones are
    uint things;            // 1: there is something that they can stand in front of; 2: the ground is still to be drawn
    vec4 seen;              // the part of the picture that is seen
    vec4 within;            // as dots_within in ground.glsl
} pc;

const float OWN = 500.0, FLAT = 0.07, FLAT_TO = 1500.0;     // as in ground.glsl

float off(vec3 a, vec3 b) { b -= a; return length(a + b * clamp(-dot(a, b) / max(dot(b, b), 1e-6), 0.0, 1.0)); }     // how far it is to the line from a to b

// How far beyond the edge of the picture a tree may stand and still be seen, metres: as far as its crown reaches, and where its top comes in, farther.
// inwards: the way in from that edge, in the eyes of the camera.
float still_seen(vec3 inwards) {
    float rises = dot(inwards, pc.rise.xyz);
    return (6.12 * length(inwards) + pc.high * max(rises, 0.0)) / max(length(inwards - rises * pc.rise.xyz), 1e-3);
}

void main() {
    const ivec2 WALL[6] = ivec2[](ivec2(0, 0), ivec2(1, 0), ivec2(1, 1), ivec2(0, 0), ivec2(1, 1), ivec2(0, 1));
    int side = gl_VertexIndex / 6, k = gl_VertexIndex % 6, corner = side < 3 ? (side + WALL[k].x) % 3 : k;
    bool wall = side < 3, first = pc.things == 2u;
    vec3 at[3], up = pc.rise.xyz;
    float nearest = 1e9;
    bool there = true;
    vec4 beyond[3];         // whether it lies at the left edge of the picture, at the top, right or bottom
    for (int i = 0; i < 3; i++) {
        beyond[i] = vec4(lessThan(in_pos[i].xy, pc.seen.xy + 1.0), greaterThan(in_pos[i].xy, pc.seen.zw - 1.0));
        float ahead = pc.depth.x / (in_pos[i].z + pc.depth.y);
        there = there && in_stq[i].z > 0.0 && ahead > 0.0;
        at[i] = vec3((in_pos[i].xy - pc.lens.zw) * pc.lens.xy, 1.0) * ahead / 4.92;
        nearest = min(nearest, length(at[i]));
    }
    vec3 a = at[1] - at[0], b = at[2] - at[0], a1 = a - dot(a, up) * up, b1 = b - dot(b, up) * up;
    float area = dot(up, cross(a1, b1));
    v_side[0] = cross(b1, up) / area;
    v_side[1] = cross(up, a1) / area;
    v_up = vec2(dot(a, up), dot(b, up));
    vec2 dots[3] = vec2[](in_stq[0].xy / in_stq[0].z * pc.tex_size, in_stq[1].xy / in_stq[1].z * pc.tex_size, in_stq[2].xy / in_stq[2].z * pc.tex_size);
    v_dots = vec4(dots[1] - dots[0], dots[2] - dots[0]);
    vec4 edges = (pc.seen - pc.lens.zwzw) * pc.lens.xyxy, still = vec4(still_seen(vec3(1.0, 0.0, -edges.x)), still_seen(vec3(0.0, 1.0, -edges.y)),
                                                                       still_seen(vec3(-1.0, 0.0, edges.z)), still_seen(vec3(0.0, -1.0, edges.w)));
    vec3 eye = vec3(0.0, -dot(v_side[0], at[0]), -dot(v_side[1], at[0]));       // v_in of the camera
    eye.x = 1.0 - eye.y - eye.z;
    // A little beside it there may be some whose crowns reach over it: the other half of a square looks them up in the same picture.  But where a square ends
    // the next one has another, which may say something else.  There each has only the trees that stand on it, and as their crowns reach over that side its
    // wall is as much farther out.  Beyond the edge of the picture nobody else draws them
    vec3 room = vec3(0.0), end[3], in_[3];      // its corners then, and v_in there
    vec3 by = vec3(6.12);                       // how many metres beside each side they may stand
    bool cut = false;
    v_least = v_from = -6.12 * vec3(length(v_side[0] + v_side[1]), length(v_side[0]), length(v_side[1]));
    for (int i = 0; i < 3; i++) {
        int j = (i + 1) % 3, k = (i + 2) % 3;
        vec4 one = abs(vec4(dots[j], dots[j]) - pc.within - vec4(0.0, 0.0, 1.0, 1.0)), other = abs(vec4(dots[k], dots[k]) - pc.within - vec4(0.0, 0.0, 1.0, 1.0));
        vec4 both = beyond[j] * beyond[k] * still;
        float beside = max(max(both.x, both.y), max(both.z, both.w));
        if (beside > 0.0 || any(lessThan(max(one, other), vec4(1.1)))) { room[i] = max(v_from[i], -1.0); v_least[i] *= 0.05; }     // but what is narrow says little about the height of the ground beside it
        if (beside > 0.0) { v_least[i] = v_from[i] *= beside / 6.12; by[i] = beside; cut = true; }
    }
    for (int i = 0; i < 3; i++) {
        v_most[i] = 1.0 - v_from[i] / by[i] * max(by[(i + 1) % 3], by[(i + 2) % 3]);
        in_[i] = room;
        in_[i][i] = 1.0 - room[(i + 1) % 3] - room[(i + 2) % 3];
        vec3 out_ = in_[i].y * a + in_[i].z * b + at[0] - at[i];
        float much = min(30.0 / max(length(out_), 1e-3), 1.0);          // not as far as they meet where it is as sharp as a needle
        end[i] = at[i] + much * out_;
        in_[i] = mix(vec3(i == 0, i == 1, i == 2), in_[i], much);
    }
    int across = (side + 2) % 3;
    v_way_out = wall && eye[across] > room[across] ? across + 1 : 0;
    if (v_way_out != 0 && room[across] == 0.0) v_least[across] = v_from[across] = 0.0;
    v_high = (wall ? WALL[k].y == 1 : !first) ? pc.high : 0.0;
    // When the camera is lower than the trees they stand out above it, and a line of sight past the top of one of them leaves farther up
    float above = -dot(at[0], up) - eye.y * dot(a, up) - eye.z * dot(b, up);
    if (v_high <= 0.0 && v_way_out != 0 && !first) v_high = -pc.high;      // from above one sees the edge itself below the foot of that wall
    if (v_high > 0.0 && v_way_out != 0 && above < pc.high) {
        vec3 c[3];
        for (int i = 0; i < 3; i++) c[i] = end[i] - dot(end[i], up) * up;
        float to_it = all(greaterThanEqual(eye, room)) ? 0.0 : min(off(c[0], c[1]), min(off(c[1], c[2]), off(c[2], c[0])));
        v_high = above + (pc.high - above) * 1.1 * max(length(c[corner]) / max(to_it - 6.0, 26.0), 1.0);
    }
    v_in = in_[corner];
    v_color = max(in_color[0] * v_in.x + in_color[1] * v_in.y + in_color[2] * v_in.z, 0.0) / 128.0;
    v_dot = dots[0] + v_dots.xy * v_in.y + v_dots.zw * v_in.z - 0.5;
    v_at = end[corner] + v_high * up;
    // none stands on a steep side, nor very far away
    float wide = max(length(a), max(length(b), length(a - b)));
    float farthest = max(length(at[0]), max(length(at[1]), length(at[2]))), own = above - pc.high < FLAT * farthest ? FLAT_TO : OWN;
    bool none = first ? (wall && v_way_out == 0) || nearest - wide > own : v_way_out == 0 ? pc.things != 1u : nearest + 2.0 * wide < OWN;
    if (none || !there || abs(area) < 0.45 * length(cross(a, b)) || (nearest - wide) * pc.lens.x > pc.last * pc.scale) {
        gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
        return;
    }
    // As near as any of its trees can be.  They come from near to far, so where there is something nearer than that already nothing has to be looked up.
    // Where it is cut off at the edge of the picture there are some before that edge too
    vec3 p = v_at * 4.92;
    float near_by = cut ? 0.05 : 4.92 * max(min(at[0].z, min(at[1].z, at[2].z)) - 6.3 - pc.high * abs(up.z), 0.01);
    gl_Position = vec4(p.xy / pc.lens.xy * pc.inv_size + (pc.lens.zw * pc.inv_size - 1.0) * p.z, min(pc.depth.x / near_by - pc.depth.y, 1.0) * p.z, p.z);
}
