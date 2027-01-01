#version 450
#extension GL_GOOGLE_include_directive : require
// Trees on their own, each as far away as it is, for ground.glsl only has the ground itself to draw on.  trees.vert puts a wall on each side of a
// triangle of the ground, as high as the highest trees, and a roof on top.  Up to OWN these are all there are: where a line of sight comes to the
// ground of a triangle or goes out through one of its walls, the trees of that triangle are looked up along it.  Farther away ground.glsl draws them,
// and here come only those that stand out above the top of a hill, and those in front of a vehicle or a building.
layout(location = 0) in vec4 v_color;
layout(location = 1) in vec2 v_dot;
layout(location = 2) in vec3 v_in;
layout(location = 3) in vec3 v_at;
layout(location = 4) in float v_high;
layout(location = 5) flat in vec3 v_side[2];
layout(location = 7) flat in vec4 v_dots;
layout(location = 8) flat in vec2 v_up;
layout(location = 9) flat in vec3 v_least;
layout(location = 10) flat in int v_way_out;
layout(location = 11) flat in vec3 v_from;
layout(location = 12) flat in vec3 v_most;
layout(location = 0) out vec4 out_color;
layout(depth_less) out float gl_FragDepth;                  // never nearer than what trees.vert says
layout(set = 0, binding = 0) uniform sampler2D tex;
layout(set = 1, binding = 0) uniform sampler2D solid;       // the scene's depth
layout(set = 5, binding = 0) uniform sampler2D grown;       // what grow.frag has made of tex
layout(push_constant) uniform PC {
    vec2 inv_size, tex_size, img_size;
    float scale, high;
    vec4 lens, rise;
    vec2 depth;
    float last;
    uint things;
    vec4 seen, within;
} pc;
#include "sea.glsl"
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);
#define TREES
#include "ground.glsl"

// Whether what is seen there is ground so flat to the line of sight that its trees are drawn here (FLAT).  Then those before it have to be too, or that
// wood would begin behind them with its trunks and its shade in full view.  z: its depth, q: that as nearness, way: the line of sight, falls: how much
// that comes nearer to this ground with each metre.
bool flat_there(float z, float q, vec3 way, float falls) {
    if (is_tree(z)) return true;            // so far away no other ground has any
    if (is_house(z)) return falls < FLAT;   // that says nothing of the ground it stands on
    vec2 n;                                 // nearness grows evenly over a plane, and says which way that faces
    for (int i = 0; i < 2; i++) {
        ivec2 at = ivec2(gl_FragCoord.xy), next = i == 0 ? ivec2(1, 0) : ivec2(0, 1);
        float a = nearness(texelFetch(solid, at + next, 0).r) - q, b = q - nearness(texelFetch(solid, max(at - next, ivec2(0)), 0).r);
        n[i] = (abs(a) < abs(b) ? a : b) * pc.scale / sea.ray[i];
    }
    return q < FLAT * length(way) * -dot(vec3(n, q - dot(n, way.xy)), pc.rise.xyz);
}

void main() {
    vec3 way = look(gl_FragCoord.xy / pc.scale), s = out_there(v_at), v = normalize(s);
    float each = length(way) / 4.92, t = length(s);         // each: metres of the line of sight for each unit ahead
    vec2 a = vec2(dot(v_side[0], sea.l_east.xyz), dot(v_side[0], sea.l_north.xyz)), b = vec2(dot(v_side[1], sea.l_east.xyz), dot(v_side[1], sea.l_north.xyz));
    vec2 slope = v_up.x * a + v_up.y * b;
    float falls = dot(slope, v.xy) - v.z, seen = 1e7, z = 0.0, q = 0.0;     // falls: metres that the line of sight comes nearer to that ground with each
    in_per_metre = mat2x3(-a.x - b.x, a.x, b.x, -a.y - b.y, a.y, b.y);
    // near the camera they are so low (room_for) that it passes over all of them, if it does so where it leaves
    float most = 0.6 * max(length(s.xy) - 13.8, 0.0);
    if ((v_way_out != 0 || pc.things == 2u) && s.z > most - BELOW && v_high > most + 6.12 * length(slope) - 0.3) discard;
    // where it has left the triangle itself: the room above that may reach farther
    vec3 grows = in_per_metre * v.xy;
    float since = 0.0;
    for (int i = 0; i < 3; i++) if (v_in[i] < 0.0 && grows[i] < 0.0) since = max(since, v_in[i] / grows[i]);
    float edge = t - min(since, 30.0);
    if (pc.things != 2u) {
        z = max(texelFetch(solid, ivec2(gl_FragCoord.xy), 0).r, 0.0);
        q = nearness(z);
        if (q > 1e-7) seen = each / q;
        if (seen < edge && (v_way_out == 0 || seen < edge - 7.0 || !is_tree(z))) discard;       // crowns that stand behind that edge reach over it
    }
    // how high what is seen there is above that ground.  Below 0 it lies farther down: behind the top of a hill.
    float over = v_high + (t - seen) * falls;
    float own = falls < FLAT ? FLAT_TO : OWN;
    if (pc.things == 2u ? edge > own || falls <= 0.0 && v_way_out == 0
        : v_way_out == 0 ? over <= 1.0 || t + v_high / max(falls, 0.01) <= own || !taken(sea.eye.xy + v.xy * seen)
        : edge <= own || v_high + since * falls < 0.0 || falls > 0.0 && over > -0.1 && (seen > FLAT_TO || !flat_there(z, q, way, falls))) discard;
    // as in ground.glsl, so that a tree goes on where that ends
    float pixel = t * sea.l_lens.x / pc.scale, near = 1.0 - smoothstep(0.5 * LAST, LAST, pixel);
    sparse = 1.0 - too_steep(inversesqrt(1.0 + dot(slope, slope)));
    if (sparse <= 0.0) discard;
    float tall = pc.high * smoothstep(0.0, 0.6, near);
    if (tall < 0.5) discard;
    // A step along it is a metre down.  Where it hardly falls, or rises, as it does to the tops of trees that are higher than the camera, it is a longer way
    float down = max(falls, 0.06), rise = falls < 0.06 ? falls / 0.06 : 1.0;
    dots_at = v_dot;
    dots_within = pc.within;
    dots_per_metre = mat2(v_dots.xy * a.x + v_dots.zw * b.x, v_dots.xy * a.y + v_dots.zw * b.y);
    in_at = v_in;
    in_least = v_least;
    in_most = v_most;
    in_from = v_from;
    vec2 here = place_at = sea.eye.xy + s.xy;
    vec3 p = vec3(here + v.xy * v_high / down, v_high * (1.0 - rise)), back = vec3(-v.xy / down, rise), above = vec3(-slope, v_high + t * falls);
    // from the side where it comes in, but not behind the camera, to as far as a crown reaches beyond that where it leaves
    float top = v_high, low = max(v_high + (t - seen) * down, 0.0), eye = v_high + t * down;
    if (v_way_out != 0 || pc.things == 2u) top += over_it(v) * down;
    if (rise < 1.0) low = rise > 0.0 ? max(low, -p.z / rise) : max(v_high + (t - seen) * down, rise < 0.0 ? (tall - p.z) / rise : -1e9);
    if (v_way_out != 0) low = max(low, v_high - (v_from[v_way_out - 1] < 0.0 ? 0.0 : REACH * APART * down / max(length(v.xy), 1e-3)));
    top = min(top, min(rise > 0.0 ? (tall - p.z) / rise : 1e9, eye - 2.0 * down));
    if (top <= low || rise <= 0.0 && p.z + rise * top >= tall) discard;
    vec2 some = any_from_to(p.xy - here + back.xy * top, p.xy - here + back.xy * low);
    if (some.x > some.y) discard;
    vec3 to = normalize(sea.shine.xyz + vec3(0.0, 0.0, 1e-3));
    vec2 light = to.xy / max(to.z, 0.35);
    float wide = sea.l_lens.x / pc.scale;       // of a pixel, for each metre that it is away
    vec4 met = vec4(low, 0.0, 0.0, 1.0), crown, none, grown = vec4(0.0), nothing;
    ivec3 whose = ivec3(0, 0, -1), nobody;
    trees_met(p, back, mix(top, low, some.x), mix(top, low, some.y), here, tall, above, wide * vec2(t + v_high / down, -1.0 / down), 0.55, met, crown, whose, grown);
    // below the crowns of a wood there is what grows between them, as in ground.glsl.  Not at its edge, nor in a small group: there it would be seen
    // from the side, and is as flat as a table
    float young = young_at(p, back, eye, low, tall);
    vec3 amid = p + back * young;
    if (whose.z < 7 && whose.z >= 0) young = -1e9;
    if (pc.high == TALL && young > met.x && young > low && young <= top && amid.z > 0.0 && !taken(amid.xy)) {       // and not in gardens
        vec2 off = amid.xy - here;
        vec4 wood = elsewhere(off) ? vec4(0.0) : growth(off);
        if (wood.w > 0.6 && min(min(grown_there(off + vec2(7.0, 0.0)).w, grown_there(off - vec2(7.0, 0.0)).w),
                                min(grown_there(off + vec2(0.0, 7.0)).w, grown_there(off - vec2(0.0, 7.0)).w)) > 0.6) {
            if (v_way_out == 0 && pc.things == 2u && all(greaterThanEqual(v_in, vec3(0.0)))) discard;      // on its own ground that is up to ground.glsl
            vec4 few = trees(amid.xy + 31.0, 4.0, 0.95 * wood.w, wide * (t + (v_high - young) / down));
            met = vec4(young, normalize(vec3(few.yz, 0.35 + sqrt(max(1.0 - dot(few.yz, few.yz), 0.0)))));
            grown = vec4(wood.rgb, few.w);
            crown = vec4(amid.xy, 0.0, few.x);
            whose = ivec3(0, 0, -2);
        }
    }
    if (whose.z == -1) discard;
    vec3 there = p + back * met.x;
    vec4 shaded = vec4(there.z + 0.3, 0.0, 0.0, 1.0);
    in_least = vec3(-1e9);
    in_most = vec3(1e9);
    if (v_way_out != 0) in_least[v_way_out - 1] = 0.0;
    trees_met(vec3(there.xy - light * there.z, 0.0), vec3(light, 1.0), tall, shaded.x, here, tall, ALL, vec2(0.0), -1.0, shaded, none, nobody, nothing);
    float along = t + (v_high - met.x) / down, ahead = along / each;
    pixel = along * wide;       // the tree is nearer than the ground behind it, or the wall
    bunched = 1.0 - smoothstep(0.05, 0.12, pixel);
    vec3 hit = v * along, c = grown.rgb * (0.80 + 0.40 * sea_noise(crown.xy / 55.0 + 7.7).x);
    float shade = smoothstep(0.3, 2.5, shaded.x - there.z), sun = 0.3 + 0.7 * past_clouds(hit, 1.0), lit;
    if (whose.z == -2) lit = leaves_lit(there, met.yzw, 1.5 * crown.w - 0.25, -1.0, max(shade, 0.3), grown.w, c, pixel, down, v, to, sun);
    else if (whose.z == 7) lit = 0.35 + 0.65 * sun * (1.0 - shade);
    else lit = leaves_lit(leaves_on, met.yzw, to_next_bough(there, crown, whose, grown.w), up_it(there.z, tall * min(room_for(crown.xy, above) / high_of(grown.w, tall), 1.0)), shade, grown.w, c, pixel, down, v, to, sun);
    if (ahead > mix(sea.reach.y, sea.reach.z, 0.5) || near < 0.2) discard;
    lit = mix(0.85, lit, smoothstep(0.2, 0.9, near));       // where the last ones are they get lost in the picture of the ground, or they would be strings of beads
    // close by one looks at them from the side, and sees what the sky alone lights: that is dark, but not black
    lit = clamp(length(vec2(lit, 0.26 * (1.0 - smoothstep(0.10, 0.30, pixel)))), 0.1, 2.2);
    // and then as in gs.frag
    c = min(c * lit * in_the_light(hit, pixel, true), 1.0);
    out_color = vec4(mix(haze_along(normalize(way)), c, clear_after(along)), 1.0);
    // near the edge of a triangle its neighbour has the same tree: that comes from the one it stands on, whichever is drawn first
    vec3 foot = in_at + in_per_metre * (crown.xy - here);
    float outside = -min(foot.x, min(foot.y, foot.z));
    if (outside > 0.0) ahead *= 1.001 + 0.1 * outside;
    gl_FragDepth = of_tree(pc.depth.x / ahead - pc.depth.y);
}
