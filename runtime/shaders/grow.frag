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

// Whether a bright dot is part of a street: it goes on for a long way, as bright all along, and is narrow.
bool in_street(ivec2 i) {
    vec2 far = vec2(0.0), near = vec2(0.0);     // how much of the 12 dots to both sides is as bright, and of the first 5: to the east and west, and the north and south
    for (int way = 0; way < 2; way++) {
        ivec2 one = ivec2(1 - way, way);
        float a = photo_at(i - 13 * one), b = photo_at(i - 12 * one), here = (photo_at(i - one) + photo_at(i) + photo_at(i + one)) / 3.0;
        for (int k = -12; k <= 12; k++) {
            float c = photo_at(i + (k + 1) * one);
            if (k != 0 && abs((a + b + c) / 3.0 - here) < 0.25 * max(here, 0.1)) {
                far[way] += 1.0 / 24.0;
                if (abs(k) <= 5) near[way] += 0.1;
            }
            a = b;
            b = c;
        }
    }
    return far.x > 0.74 && near.y < 0.56 || far.y > 0.74 && near.x < 0.56;
}
// Whether a bright dot stands out by itself, as a farm does among its trees and fields.
bool stands_out(ivec2 i) {
    float y[121], ring = 0.0, here = 0.0;
    for (int k = 0; k < 121; k++) {
        ivec2 at = ivec2(k % 11, k / 11) - 5;
        y[k] = photo_at(i + at);
        if (max(abs(at.x), abs(at.y)) > 3) ring += y[k] / 72.0;
    }
    for (int k = 0; k < 9; k++) here += y[(4 + k / 3) * 11 + 4 + k % 3] / 9.0;
    if (here < 0.16 || here < 1.45 * ring) return false;
    for (int n = 0; n < 49; n++) if (n != 24) {         // nothing beside it is brighter
        float there = 0.0;
        for (int k = 0; k < 9; k++) there += y[(1 + n / 7 + k / 3) * 11 + 1 + n % 7 + k % 3] / 9.0;
        if (there > here || there == here && n < 24) return false;
    }
    return true;
}
// The house on a dot in the country near a town, where they stand by themselves: two dots long, with a ridge.  As from house_of.
vec3 farm_of(ivec2 i) {
    const ivec2 BESIDE[5] = ivec2[5](ivec2(0), ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));
    for (int k = 0; k < 5; k++) {           // it stands out itself, or it is the brightest beside one that does
        ivec2 at = i + BESIDE[k];
        if (!stands_out(at)) continue;
        int best = 1;
        for (int n = 2; n < 5; n++) if (photo_at(at + BESIDE[n]) > photo_at(at + BESIDE[best])) best = n;
        if (k == 0 || at + BESIDE[best] == i) return vec3(3.6 / HOUSES, best < 3 ? 0.5 : 1.0, fract(31.0 * sea_hash(at)));
    }
    return vec3(0.0);
}
// Whether a bright dot is no roof, but part of a quay, a pier, a motorway or a railway yard.  Whichever way one goes from a roof, there is soon a shadow, a
// garden or a lane; from there one comes to the water over ground that is about as bright, or gets along for 50 dots, which are more than 300 metres.  Or
// there is water on both sides, 13 dots apart at most: then it is a bridge.
bool paved(ivec2 i) {
    float y = photo_at(i), least = max(0.6 * y, 0.2), along[8], wet[8];
    if (y < 0.2) return false;
    ivec2 all = textureSize(photo, 0);
    for (int w = 0; w < 16; w++) {
        vec2 way = vec2(cos(0.3927 * float(w)), sin(0.3927 * float(w)));
        int dark = 0, darker = 0, n = w & 7;
        if (w < 8) along[w] = wet[w] = 0.0;
        for (int k = 1; k < 50; k += 2) {
            vec4 c = texelFetch(photo, (i + ivec2(floor(way * float(k) + 0.5)) + all) % all, 0);
            if (c.a < 0.95) {
                if (k < 30 && darker < 2) return true;
                wet[n] += float(k) - 99.0;
                break;
            }
            float there = dot(c.rgb, LUMA);
            if (there < 0.75 * y) dark++;
            if (there < least) darker++;
            if (dark < 2) along[n] += 2.0;
            else if (darker > 1 && k > 12) break;
        }
        wet[n] += 99.0;
    }
    for (int w = 0; w < 8; w++) if (wet[w] <= 13.0 || along[w] >= 50.0 && y > 0.27) return true;
    return false;
}
// It is found before the houses are, and written down in the place of how much of a wood there is, where a tree never has so little.
const float PAVED = 1.0 / 255.0;
// Whether that is so on the dot itself or on most of those around it: a car park beside a motorway, or a brighter spot on a quay.  tex: what has been written down.
bool paved_there(ivec2 i) {
    ivec2 all = textureSize(tex, 0);
    int much = 0;
    for (int k = 0; k < 25; k++) {
        float a = texelFetch(tex, (i + ivec2(k % 5, k / 5) - 2 + all) % all, 0).a;
        if (a > 0.5 * PAVED && a < 1.5 * PAVED) much += k == 12 ? 25 : 1;
    }
    return much > 11;
}
// The house whose roof that dot of the picture of a town is.  x: how high its walls are, in parts of HOUSES, 0: it is none; y: how its roof lies,
// 0: it is flat, 0.5: its ridge runs from west to east, 1: from south to north; z: a number of its own.  A roof is brighter than what is around it, or it
// is so large that there is nothing else, and as bright as no street is.  It has one or two storeys of three metres, and an edge.
vec3 house_of(ivec2 i) {
    float y = photo_at(i), mean = 0.0, dark = 0.0;
    ivec2 all = textureSize(photo, 0);
    for (int k = 0; k < 49; k++) {
        vec4 c = texelFetch(photo, (i + ivec2(k % 7, k / 7) - 3 + all) % all, 0);
        if (c.a < 0.95) return vec3(0.0);       // by the water there are quays and piers
        float there = dot(c.rgb, LUMA);
        mean += there / 49.0;
        if (there < sea.l_woods.z) dark += 1.0 / 49.0;
    }
    if (built_there(i / 64) < 0.0) return farm_of(i);
    if (sea.l_woods.z > 0.1 && dark < 0.2) return vec3(0.0);        // there it is as bright where nothing stands, but beside a house there is a shadow, or a garden
    float least = max(1.18 * mean, sea.l_woods.z), own = sea_hash(i / 3);
    if (y < min(least, sea.l_woods.w) || in_street(i) || paved_there(i)) return vec3(0.0);
    if (y > sea.l_woods.w) return vec3(6.6 / HOUSES, 0.0, own);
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
    float built = pc.tile.x == 0.0 ? built_there(ivec2(gl_FragCoord.xy) / 64) : 0.0;
    dots_town = built >= HOUSED;
    only_green = built >= 1.0 && !dots_town;
    dots_all = pc.img_size;
    dots_level = log2(pc.finer);
    vec2 first = floor(gl_FragCoord.xy / pc.tile) * pc.tile;
    dots_within = pc.tile.x > 0.0 ? vec4(first, first + pc.tile - 1.0) : vec4(-1e4, -1e4, 1e4, 1e4);
    // it looks two and a half dots to each side: so half of them two and three, the others three and two
    ivec2 i = ivec2(gl_FragCoord.xy);
    vec4 c = grows_at(vec2(i) + 0.25 - 0.5 * vec2((i.x + i.y) & 1, (i.x / 2 + i.y) & 1));
    if (c.a < 1.5 * PAVED) c.a = 0.0;
    if (dots_town) {
        for (int k = 0; k < 25; k++) {          // the edge of a quay is as dark as a wood
            ivec2 all = textureSize(photo, 0);
            if (texelFetch(photo, (i + ivec2(k % 5, k / 5) - 2 + all) % all, 0).a < 0.95) c.a = 0.0;
        }
        if (c.a <= 0.04 && sea.l_woods.w < 1.0 && paved(i)) c.a = PAVED;        // where the ground is as bright as a roof nothing can be said of it
    }
    out_color = vec4(sqrt(c.rgb), c.a);
}
