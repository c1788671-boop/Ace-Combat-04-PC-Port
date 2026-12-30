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
layout(location = 0) out vec4 out_color;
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

void main() {
    vec3 way = look(gl_FragCoord.xy / pc.scale), s = out_there(v_at), v = normalize(s);
    float each = length(way) / 4.92, t = length(s);         // each: metres of the line of sight for each unit ahead
    vec2 a = vec2(dot(v_side[0], sea.l_east.xyz), dot(v_side[0], sea.l_north.xyz)), b = vec2(dot(v_side[1], sea.l_east.xyz), dot(v_side[1], sea.l_north.xyz));
    vec2 slope = v_up.x * a + v_up.y * b;
    float down = dot(slope, v.xy) - v.z, seen = 1e7;
    if (pc.things != 2u) {
        float q = nearness(max(texelFetch(solid, ivec2(gl_FragCoord.xy), 0).r, 0.0));
        if (q > 1e-7) seen = each / q;
        if (seen < t) discard;
    }
    // how high what is seen there is above that ground.  Below 0 it lies farther down: behind the top of a hill
    float over = v_high + (t - seen) * down;
    if (pc.things == 2u ? t > OWN || down <= 0.0 && v_way_out == 0
        : v_way_out == 0 ? over <= 1.0 || t + v_high / max(down, 0.01) <= OWN || !taken(sea.eye.xy + v.xy * seen) : t <= OWN || over > -0.1) discard;
    // as in ground.glsl, so that a tree goes on where that ends
    float pixel = t * sea.l_lens.x / pc.scale, near = (1.0 - smoothstep(0.5 * LAST, LAST, pixel)) * (1.0 - smoothstep(0.75, 0.45, inversesqrt(1.0 + dot(slope, slope))));
    float tall = tallest(max(v_high + t * down, 0.06 * t)) * smoothstep(0.0, 0.6, near);
    if (tall < 0.5) discard;
    down = max(down, 0.06);
    dots_at = v_dot;
    dots_within = pc.within;
    dots_per_metre = mat2(v_dots.xy * a.x + v_dots.zw * b.x, v_dots.xy * a.y + v_dots.zw * b.y);
    in_at = v_in;
    in_per_metre = mat2x3(-a.x - b.x, a.x, b.x, -a.y - b.y, a.y, b.y);
    in_least = v_least;
    vec2 here = sea.eye.xy + s.xy, p = here + v.xy * v_high / down, aside = -v.xy / down;
    // from the side where it comes in to as far as a crown reaches beyond that where it leaves
    float top = v_high, low = max(v_high + (t - seen) * down, 0.0);
    if (v_way_out != 0 || pc.things == 2u) top += over_it(v) * down;
    if (v_way_out != 0) low = max(low, v_high - REACH * APART * down / max(length(v.xy), 1e-3));
    top = min(top, tall);
    vec3 to = normalize(sea.shine.xyz + vec3(0.0, 0.0, 1e-3));
    vec2 light = to.xy / max(to.z, 0.35);
    bunched = 1.0 - smoothstep(0.05, 0.12, pixel);
    vec4 met = vec4(low, 0.0, 0.0, 1.0), crown, none, grown = vec4(0.0), nothing;
    ivec3 whose = ivec3(0, 0, -1), nobody;
    trees_met(p, aside, top, low, here, tall, 0.55 * (1.0 - smoothstep(0.35, 0.80, pixel)), met, crown, whose, grown);
    // below the crowns of a wood there is what grows between them, as in ground.glsl.  Not at its edge, nor in a small group: there it would be seen
    // from the side, and is as flat as a table
    float young = 0.42 * tall;
    if (whose.z < 7 && whose.z >= 0) young = 0.0;
    if (young > met.x && young > low && !taken(p + aside * young)) {
        vec2 off = p + aside * young - here;
        vec4 wood = growth(off);
        if (wood.w > 0.6 && min(min(grown_there(off + vec2(7.0, 0.0)).w, grown_there(off - vec2(7.0, 0.0)).w),
                                min(grown_there(off + vec2(0.0, 7.0)).w, grown_there(off - vec2(0.0, 7.0)).w)) > 0.6) {
            if (v_way_out == 0 && pc.things == 2u) discard;     // on its own ground that is up to ground.glsl
            vec4 few = trees(p + aside * young + 31.0, 4.0, 0.95 * wood.w, pixel);
            met = vec4(young, normalize(vec3(few.yz, 0.35 + sqrt(max(1.0 - dot(few.yz, few.yz), 0.0)))));
            grown = vec4(wood.rgb, few.w);
            crown = vec4(p + aside * young, 0.0, few.x);
            whose = ivec3(0, 0, -2);
        }
    }
    if (whose.z == -1) discard;
    vec3 there = vec3(p + aside * met.x, met.x);
    vec4 shaded = vec4(met.x + 0.3, 0.0, 0.0, 1.0);
    in_least = vec3(-1e9);
    if (v_way_out != 0) in_least[v_way_out - 1] = 0.0;
    trees_met(there.xy - light * met.x, light, tall, shaded.x, here, tall, -1.0, shaded, none, nobody, nothing);
    float along = t + (v_high - met.x) / down, ahead = along / each;
    vec3 hit = v * along, c = grown.rgb * (0.80 + 0.40 * sea_noise(crown.xy / 55.0 + 7.7).x);
    float shade = smoothstep(0.3, 2.5, shaded.x - met.x), sun = 0.3 + 0.7 * past_clouds(hit, 1.0), lit;
    if (whose.z == -2) lit = leaves_lit(there, met.yzw, 1.5 * crown.w - 0.25, -1.0, max(shade, 0.3), grown.w, c, pixel, down, v, to, sun);
    else if (whose.z == 7) lit = 0.35 + 0.65 * sun * (1.0 - shade);
    else lit = leaves_lit(leaves_on, met.yzw, to_next_bough(there, crown, whose, grown.w), up_it(met.x, tall), shade, grown.w, c, pixel, down, v, to, sun);
    if (ahead > mix(sea.reach.y, sea.reach.z, 0.5)) discard;
    // and then as in gs.frag
    c = min(c * clamp(lit, 0.1, 2.2) * in_the_light(hit, along * sea.l_lens.x / pc.scale, true), 1.0);
    out_color = vec4(mix(haze_along(normalize(way)), c, clear_after(along)), 1.0);
    gl_FragDepth = of_tree(pc.depth.x / ahead - pc.depth.y);
}
