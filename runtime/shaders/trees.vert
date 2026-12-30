#version 450
// Room for trees above each triangle of the game's ground: walls on its three sides, and the ground itself or a roof on them.  See trees.frag.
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

const float OWN = 500.0;    // as in ground.glsl

void main() {
    const ivec2 WALL[6] = ivec2[](ivec2(0, 0), ivec2(1, 0), ivec2(1, 1), ivec2(0, 0), ivec2(1, 1), ivec2(0, 1));
    int side = gl_VertexIndex / 6, k = gl_VertexIndex % 6, corner = side < 3 ? (side + WALL[k].x) % 3 : k;
    bool wall = side < 3, first = pc.things == 2u;
    vec3 at[3], up = pc.rise.xyz;
    float nearest = 1e9;
    bool there = true;
    bvec3 beyond;
    for (int i = 0; i < 3; i++) {
        beyond[i] = any(lessThan(in_pos[i].xy, pc.seen.xy + 1.0)) || any(greaterThan(in_pos[i].xy, pc.seen.zw - 1.0));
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
    vec3 eye = vec3(0.0, -dot(v_side[0], at[0]), -dot(v_side[1], at[0]));       // v_in of the camera
    eye.x = 1.0 - eye.y - eye.z;
    int across = (side + 2) % 3;
    v_way_out = wall && eye[across] > 0.0 ? across + 1 : 0;
    // a little beside it there may be some whose crowns reach over it; beyond the edge of the picture nobody else draws them
    v_least = -6.12 * vec3(length(v_side[0] + v_side[1]), length(v_side[0]), length(v_side[1]));
    for (int i = 0; i < 3; i++) if (beyond[(i + 1) % 3] && beyond[(i + 2) % 3]) v_least[i] = -1e9;
    if (v_way_out != 0) v_least[across] = 0.0;
    v_high = (wall ? WALL[k].y == 1 : !first) ? pc.high : 0.0;
    v_color = in_color[corner] / 128.0;
    v_dot = dots[corner] - 0.5;
    v_in = vec3(corner == 0, corner == 1, corner == 2);
    v_at = at[corner] + v_high * up;
    // none stands on a steep side, nor very far away
    float wide = max(length(a), max(length(b), length(a - b)));
    bool none = first ? (wall && v_way_out == 0) || nearest - wide > OWN : v_way_out == 0 ? pc.things != 1u : nearest + 2.0 * wide < OWN;
    if (none || !there || abs(area) < 0.45 * length(cross(a, b)) || (nearest - wide) * pc.lens.x > pc.last * pc.scale) {
        gl_Position = vec4(0.0, 0.0, -2.0, 1.0);
        return;
    }
    vec3 p = v_at * 4.92;
    gl_Position = vec4(p.xy / pc.lens.xy * pc.inv_size + (pc.lens.zw * pc.inv_size - 1.0) * p.z, pc.depth.x - pc.depth.y * p.z, p.z);
}
