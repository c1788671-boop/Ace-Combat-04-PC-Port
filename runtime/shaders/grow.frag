#version 450
#extension GL_GOOGLE_include_directive : require
// What grows on each dot of one of the game's pictures of the ground, made once for each of them.  rgb: the root of its colour, a: how much of a wood
// it is.  ground.glsl asks for that at every tree that may stand in the way.
layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(set = 1, binding = 0) uniform sampler2D photo;       // for any_woods: the game's picture that tex was made from
layout(push_constant) uniform PC {
    vec2 tile, img_size;    // tile: how many dots each of its tiles has, 0: they belong side by side, and it begins anew at its edges; img_size: and the whole of it
    float finer, open;      // finer: one from a texture pack has so many instead of one, 0: see any_woods in ground.glsl; open: the picture says itself where there is water
    vec4 light;             // the colour of the game's light, made as bright as 1
} pc;
#define v_color pc.light
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
#include "sea.glsl"
#define GROW
#include "ground.glsl"

const int DOTS = 3;         // SPARE metres

float photo_at(ivec2 i) { ivec2 all = textureSize(photo, 0); return dot(texelFetch(photo, (i + all) % all, 0).rgb, LUMA); }

// The house whose roof that dot of the picture of a town is.  x: how high its walls are, in parts of HOUSES, 0: it is none; y: how its roof lies,
// 0: it is flat, 0.5: its ridge runs from west to east, 1: from south to north; z: a number of its own.  A roof is brighter than what is around it, or it
// is so large that there is nothing else, and as bright as no street is.  It has one or two storeys of three metres, and an edge.
vec3 house_of(ivec2 i) {
    if (texelFetch(photo, i, 0).a < 0.95) return vec3(0.0);     // water
    float y = photo_at(i), mean = 0.0;
    for (int k = 0; k < 49; k++) mean += photo_at(i + ivec2(k % 7, k / 7) - 3) / 49.0;
    float least = 1.18 * max(mean, 0.05), own = sea_hash(i / 3);
    if (y > 0.42) return vec3(6.6 / HOUSES, 0.0, own);
    if (y < least) return vec3(0.0);
    bool row = photo_at(i + ivec2(1, 0)) > least || photo_at(i - ivec2(1, 0)) > least, column = photo_at(i + ivec2(0, 1)) > least || photo_at(i - ivec2(0, 1)) > least;
    return vec3((own < 0.5 ? 3.6 : 6.6) / HOUSES, row && column ? 0.0 : row || !column && fract(7.0 * own) > 0.5 ? 0.5 : 1.0, fract(31.0 * own));
}

void main() {
    if (pc.finer == 0.0) {          // tex is what has come out of this before: whether that is enough for a tree (trees_met), there or up to DOTS beside it
        ivec2 i = ivec2(gl_FragCoord.xy) - DOTS, all = textureSize(tex, 0);
        float most = 0.0;
        for (int y = 0; y <= 2 * DOTS; y++) for (int x = 0; x <= 2 * DOTS; x++) most = max(most, texelFetch(tex, (i + ivec2(x, y) + all) % all, 0).a);
        out_color = vec4(most > 0.04 ? 1.0 : 0.0, house_of(ivec2(gl_FragCoord.xy)));
        return;
    }
    dots_open = pc.open > 0.5;
    dots_all = pc.img_size;
    dots_level = log2(pc.finer);
    vec2 first = floor(gl_FragCoord.xy / pc.tile) * pc.tile;
    dots_within = pc.tile.x > 0.0 ? vec4(first, first + pc.tile - 1.0) : vec4(-1e4, -1e4, 1e4, 1e4);
    // it looks two and a half dots to each side: so half of them two and three, the others three and two
    ivec2 i = ivec2(gl_FragCoord.xy);
    vec4 c = grows_at(vec2(i) + 0.25 - 0.5 * vec2((i.x + i.y) & 1, (i.x / 2 + i.y) & 1));
    out_color = vec4(sqrt(c.rgb), c.a);
}
