#version 450
// The land beyond the game's own ground (ps2_land.c).  One instance is one tile of the map: two triangles,
// divided along the same diagonal as the game's.
layout(location = 0) in ivec2 in_place;     // on the map, east and north
layout(location = 1) in uvec4 in_high;      // of the corners, in steps of 80 game units: x z, x+1 z, x z+1, x+1 z+1
layout(location = 2) in uvec2 in_picture;   // which; 1: mirrored along x, 2: along z

layout(location = 0) out vec3 v_at;         // place in the picture, and which it is
layout(location = 1) out vec3 v_to;         // from the camera, in metres along the picture's axes

layout(push_constant) uniform PC {
    vec4 right, down, ahead;    // the picture's axes in the world; w of the first two: focal lengths over half the target
    vec4 at;                    // the camera, metres; w here and in ahead: the middle of the picture in the target
    vec4 depth;                 // stored depth = x + y / metres ahead
    vec4 tint;
} pc;

invariant gl_Position;          // the same in the pass that finds the nearest and in the one that paints it

void main() {
    const int CORNER[6] = int[6](0, 1, 3, 0, 3, 2);
    int k = CORNER[gl_VertexIndex];
    ivec2 at = ivec2(k & 1, k >> 1);
    vec3 to = vec3(vec2(in_place + at - 128) * (2048.0 / 4.92), float(in_high[k]) * (80.0 / 4.92)) - pc.at.xyz;
    v_to = vec3(dot(to, pc.right.xyz), dot(to, pc.down.xyz), dot(to, pc.ahead.xyz));
    v_at = vec3((in_picture.y & 1u) != 0u ? 1 - at.x : at.x, (in_picture.y & 2u) != 0u ? 1 - at.y : at.y, in_picture.x);
    gl_Position = vec4(v_to.x * pc.right.w + v_to.z * pc.ahead.w, v_to.y * pc.down.w + v_to.z * pc.at.w,
                       pc.depth.x * v_to.z + pc.depth.y, v_to.z);
}
