// Clouds with volume, shared by cloud.frag, cloud_mix.frag and puff.vert.  Lengths are metres, axes
// east, north, up; ps2_cloud.c fills the block.
#ifndef CLOUD_SET
#define CLOUD_SET 2
#endif
const int MOST = 32;
layout(set = CLOUD_SET, binding = 0) uniform Clouds {
    vec4 right, down, ahead;    // the picture's axes; w: how many clouds, seconds, steps through one
    vec4 lens;                  // focal lengths and middle, in the game's pixels
    vec4 sun;                   // direction to the sun
    vec4 shade, lit;            // the mission's cloud colours; lit.w: 1 for wisps close by
    vec4 depth;                 // stored depth = x / distance - y; z: where the sky begins
    vec4 place[MOST];           // middle, seen from the camera; w: seed
    vec4 size[MOST];            // half sizes sideways and upwards; z: how solid, 0 to 1
} cloud;

// Distance ahead of the camera; AC4's unit is 1 / 4.92 metre.
float ahead_of(float z) { return z <= cloud.depth.z ? 1e6 : cloud.depth.x / (4.92 * (z + cloud.depth.y)); }
