#version 450
#extension GL_GOOGLE_include_directive : require
// What grows on each dot of one of the game's pictures of the ground, made once for each of them.  rgb: the root of its colour, a: how much of a wood
// it is.  ground.glsl asks for that at every tree that may stand in the way.
layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(push_constant) uniform PC {
    vec2 tile, img_size;    // tile: how many dots each of its tiles has, img_size: and the whole of it
    float finer, open;      // finer: one from a texture pack has so many instead of one; open: the picture says itself where there is water
    vec4 light;             // the colour of the game's light, made as bright as 1
} pc;
#define v_color pc.light
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
#include "sea.glsl"
#define GROW
#include "ground.glsl"

void main() {
    dots_open = pc.open > 0.5;
    dots_all = pc.img_size;
    dots_level = log2(pc.finer);
    vec2 first = floor(gl_FragCoord.xy / pc.tile) * pc.tile;
    dots_within = vec4(first, first + pc.tile - 1.0);
    // it looks two and a half dots to each side: so half of them two and three, the others three and two
    ivec2 i = ivec2(gl_FragCoord.xy);
    vec4 c = grows_at(vec2(i) + 0.25 - 0.5 * vec2((i.x + i.y) & 1, (i.x / 2 + i.y) & 1));
    out_color = vec4(sqrt(c.rgb), c.a);
}
