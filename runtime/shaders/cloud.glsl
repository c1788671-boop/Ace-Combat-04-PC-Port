// Clouds with volume, shared by cloud.frag, cloud_mix.frag and cloud_way.frag.  Lengths are metres, axes
// east, north, up; ps2_cloud.c fills the block.
layout(set = 2, binding = 0) uniform Clouds {
    vec4 right, down, ahead;    // the picture's axes; w: 0, or the limit for clouds of ice; how many metres around the camera are free of clouds; steps
    vec4 lens;                  // focal lengths and middle, in the game's pixels
    vec4 sun;                   // direction to the sun; w: 1 for a layer without a hole
    vec4 shade, lit;            // the mission's cloud colours; w: how much light comes through them where they close the sky; how much
                                // higher than the rest of the layer its highest towers reach, 1: it has none
    vec4 depth;                 // stored depth = x / distance - y; z: where the sky begins
    vec4 layer;                 // height of its middle above the camera, how far it reaches up and down; w: 1 / width of a billow's tile
    vec4 map;                   // where the camera is on the map of the clouds; z: how much of it is a metre; w: how far they are drawn
    vec4 from;                  // where the camera is among the billows, in tiles
    vec4 fog, high;             // the haze: below the horizon, and 45 degrees up; fog.w: metres after which a third is left in it
    vec4 haze[48];              // and around the horizon, as in sea.glsl
    vec4 glow;                  // the colour of the haze around the sun, w: how much of it there is
    vec4 snow;                  // showers: where the camera is on the map of the swells; how high above the sea; w: the light that is lost
                                // in a metre of the hardest, 0: none
} cloud;

// Distance ahead of the camera; AC4's unit is 1 / 4.92 metre.
float ahead_of(float z) { return z <= cloud.depth.z ? 1e6 : cloud.depth.x / (4.92 * (z + cloud.depth.y)); }
