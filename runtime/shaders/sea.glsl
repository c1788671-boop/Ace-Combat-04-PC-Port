// Modern sea and haze, shared by gs.frag (water in the ground tiles), sea.frag (the
// sea beyond them) and light.frag.  Lengths are metres; ps2_sea.c solves the camera
// from the frame's own geometry.
const int WAVES = 8, HAZE = 48, HAZE_LOW = 16;
layout(set = 2, binding = 0) uniform Sea {
    vec4 px, py, pq;        // screen position (x, y, 1) to metres east and north of the camera, times q; and to q
    vec4 eye;               // where the camera is over the sea; z: height above it; w: 1 when solved
    vec4 horizon, high, deep;   // colours: sky at the horizon, sky 45 degrees up, looking down into the water
    vec4 fog;               // the game's fog colour; w: 1 when the fog is known
    vec4 view;              // xy: fog amount = x * distance in game units + y; z: internal resolution; w: how much of the map is sea
    vec4 wave[WAVES];       // direction, 1 / wavelength, slope
    vec4 drift[WAVES];      // xy: how far the wave has moved, in wavelengths
    vec4 depth;             // stored depth = x / distance - y; z: where the sky begins
    vec4 ray;               // 1 / focal lengths, middle of the picture
    vec4 rise;              // upwards in the picture's axes: right, down, ahead
    vec4 reach;             // x: metres after which a third is left in the haze; yz: from where to where, in game units
                            // ahead, the game's ground gives way to land.frag's; w: 1 when one haze lies over all, 2 when it is thick mist
    vec4 shine, glow;       // direction to the sun: east, north, up; w: 1 in country with woods; the colour of its reflection, w: how much of it
    vec4 haze[HAZE];        // the sky's colours around the horizon, 0.01 apart in the sine of the angle
    // light on aircraft (ps2_craft.h), directions in the camera's axes: right, down, ahead
    vec4 lens;              // 1 / focal lengths, middle of the picture
    vec4 sun, up;           // w: how much a unit is in the shadow map; 1 when there is one
    vec4 sunlight, above, below;        // colours of the light
    vec4 c_sky, c_line, c_ground;       // colours that are mirrored
    vec4 map[3];            // position to place in the shadow map
    // water on the canopy (ps2_cloud.h), directions in the camera's axes too
    vec4 wind, side, over;  // against the wind, and across it; w: how wet, how far the water has run, the wind's strength
    vec4 g_lens, g_sun;     // focal lengths and middle; direction to the sun, w: how much of it arrives
    vec4 g_area;            // the picture's size in the game's pixels; z: stored depth of the cockpit; w: how wet
                            // the lens of a camera outside is
    vec4 g_up;              // upwards in the world; w: how hard it snows, from where the rain would come
    vec4 g_oil;             // oil on it: how much, for how many seconds, a number of its own; w: 1 on the canopy
    vec4 g_rain, g_fall;    // where the rain in the air comes from, w: how hard it rains; across that, w: how far it has come
    vec4 g_air;             // x: how dense the cloud around the aircraft is; y: how much of the water on the lens is from one
    // aircraft that were shot down (ps2_wreck.h): room for eight, each with eight pieces, seven cuts and twelve holes
    vec4 w_lens;            // 1 / focal lengths, middle of the picture
    vec4 w_piece[192];      // three for each piece: from the picture's axes in game units to the aircraft's in metres
    vec4 w_state[64];       // seconds since the hit, how sooty, a number of its own, glow of the fireball
    vec4 w_cut[168];        // three for each cut: its plane; along it, w: size of the teeth; x: middle, y: a number of its
                            // own, z: heat, below 0 while nothing is torn there
    vec4 w_hole[96];        // middle and radius
    vec4 w_mark[16];        // foam where something has fallen in: metres east and north of the camera, how far it reaches (0: no
                            // more of them), a number of its own and, behind the point, how much is left
    // the light on everything (ps2_light.h)
    vec4 l_lens;            // 1 / focal lengths, middle of the picture
    vec4 l_east, l_north, l_up;         // the world's axes in the picture's; w: where the camera is on l_land; 1 when there is one
    vec4 l_cast;            // where the camera is on l_clouds; how much of either map is a metre; how much sun a thick cloud holds back
    vec4 l_slant;           // metres east and north for each metre up to the sun; middle of the clouds above the camera, and how far
                            // they reach around it
    vec4 l_sunny, l_shady;  // light from the sun and from the sky, together about 1; w: how much brighter lit ground gets, 0: all
                            // stays as the game paints it; 1 when clouds close the sky, whose light the game has painted then
    vec4 l_to;              // direction to the sun in the picture's axes; w: how torn the clouds' shadows are
    vec4 l_glow;            // the haze around the sun
    vec4 l_tone, l_white;   // see light.frag
    vec4 l_place;           // where the camera is, east, north and up, in metres, begins anew after 640 of them; w: 1 when there is close_by
    vec4 l_built[64];       // which of the 16 x 16 tiles around the camera are built over, see ground.glsl
    vec4 l_woods;           // `woods` in ground.glsl: what part of it a metre is, and for how many from the camera it is sure to be there; zw: how bright
                            // roofs are at least, and large flat ones, see grow.frag
    uvec4 l_bare[8];        // which of the 32 x 32 tiles around the camera have only green trees, see ground.glsl
    uvec4 taken[512];       // where no tree grows, see ground.glsl
} sea;
layout(set = 2, binding = 1) uniform sampler2D l_clouds;    // how thick the clouds are, how high they swell; from north to south
layout(set = 2, binding = 2) uniform sampler2D l_land;      // half of how much sun the ground gets, how much of the sky it sees; from south to north

#include "sky.glsl"

#define SKY sea.depth.z             // stored depth of the sky and beyond
const float CLEARER = 1.8;

// 1 / distance; stored depth is a straight line in it.
float nearness(float z) { return (z + sea.depth.y) / sea.depth.x; }

// The stored depth of a tree says so in its last bits, which are finer than it matters: contact.glsl leaves them out.
float of_tree(float z) { return uintBitsToFloat((floatBitsToUint(z) & ~0xFFFu) | 0xA5Cu); }
bool is_tree(float z) { return (floatBitsToUint(z) & 0xFFFu) == 0xA5Cu; }
// So does that of a house in a town (ground.glsl), and it gets no farther away by that.
float of_house(float z) {
    uint was = floatBitsToUint(z), now = (was & ~0xFFFu) | 0x3A7u;
    return uintBitsToFloat(now < was ? now + 0x1000u : now);
}
bool is_house(float z) { return (floatBitsToUint(z) & 0xFFFu) == 0x3A7u; }

// The haze over sea, ground and all that stands on it: how much of a thing's own colour is left
// after so many metres.
float clear_after(float far) { return exp(-pow(far / sea.reach.x, 1.4)); }

float fog_at(float z) {
    if (sea.reach.w > 0.0) return 1.0 - clear_after(1.0 / (4.92 * nearness(z)));
    return sea.fog.w * clamp(sea.view.x / nearness(z) + sea.view.y, 0.0, 0.98);
}

// light.frag thins the game's own haze: distances from the fog colour grow by this much
float haze_gain(float z) {
    if (z <= SKY || sea.reach.w > 0.0) return 1.0;
    float f = fog_at(z);
    return (1.0 - pow(f, CLEARER)) / (1.0 - f);     // the fog as if raised to a power: gone nearby, full at its end
}

// How much of the sun the clouds let through to a place.  p: metres east, north and up from the camera, foot: metres a pixel covers.
float past_clouds(vec3 p, float foot) {
    float up = sea.l_slant.z - p.z, under = smoothstep(-sea.l_slant.w, sea.l_slant.w, up);
    if (sea.l_cast.w <= 0.0 || under <= 0.0) return 1.0;
    vec2 q = p.xy + sea.l_slant.xy * up, uv = sea.l_cast.xy + vec2(q.x, -q.y) * sea.l_cast.z;
    float wide = foot * float(textureSize(l_clouds, 0).x) * sea.l_cast.z;
    float much = textureLod(l_clouds, uv, log2(max(wide, 1.0))).r;
    if (much <= 0.0) return 1.0;
    // torn like the clouds themselves
    if (sea.l_to.w > 0.0) much += 0.30 * (textureLod(l_clouds, uv * 5.0 + 0.37, log2(max(5.0 * wide, 1.0))).g - 0.5) + 0.20 * (textureLod(l_clouds, uv * 17.0 + 0.71, log2(max(17.0 * wide, 1.0))).g - 0.5);
    return 1.0 - sea.l_cast.w * under * smoothstep(0.08, 1.0 - 0.55 * sea.l_to.w, much);
}

// What the light makes of the colour of the ground, or of a thing that stands on it, which the game has lit.
vec3 in_the_light(vec3 p, float foot, bool ground) {
    if (sea.l_sunny.w <= 0.0) return vec3(1.0);
    float sun = past_clouds(p, foot);
    if (!ground) return sqrt(sea.l_shady.rgb + sea.l_sunny.rgb * sun);
    vec2 of = vec2(1.0);
    if (sea.l_up.w > 0.0) of = textureLod(l_land, vec2(sea.l_east.w, sea.l_north.w) + p.xy * sea.l_cast.z, log2(max(foot * float(textureSize(l_land, 0).x) * sea.l_cast.z, 1.0))).rg * vec2(2.0, 1.0);
    return sqrt(sea.l_sunny.w * (sea.l_shady.rgb * of.y + sea.l_sunny.rgb * sun * of.x));
}

// From the picture's axes to the world's.
vec3 out_there(vec3 p) { return vec3(dot(p, sea.l_east.xyz), dot(p, sea.l_north.xyz), dot(p, sea.l_up.xyz)); }

float sea_hash(ivec2 p) {
    uvec2 q = uvec2(p & 4095) * uvec2(1597334673u, 3812015801u);
    uint n = (q.x ^ q.y) * 1597334673u;
    return float(n >> 8) * (1.0 / 16777216.0);
}

// smooth noise 0..1 in x, its slope in yz
vec3 sea_noise(vec2 p) {
    vec2 f = fract(p), u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    ivec2 i = ivec2(floor(p));
    float a = sea_hash(i), b = sea_hash(i + ivec2(1, 0)), c = sea_hash(i + ivec2(0, 1)), d = sea_hash(i + ivec2(1, 1));
    float k = a - b - c + d;
    return vec3(a + (b - a) * u.x + (c - a) * u.y + k * u.x * u.y, du * (vec2(b - a, c - a) + k * u.yx));
}

// The same for a wave, which must not show the squares of sea_noise: made of triangles, each corner with a slope of its own.
vec3 sea_wave(vec2 p) {
    p *= 0.396;
    ivec2 i = ivec2(floor(p + 0.366025 * (p.x + p.y)));
    vec2 a = p - vec2(i) + 0.211325 * float(i.x + i.y);
    ivec2 k = a.x > a.y ? ivec2(1, 0) : ivec2(0, 1);
    vec3 sum = vec3(0.0);
    for (int j = 0; j < 3; j++) {
        ivec2 c = j == 0 ? ivec2(0) : j == 1 ? k : ivec2(1);
        vec2 d = a - vec2(c) + 0.211325 * float(c.x + c.y);
        float w = max(0.5 - dot(d, d), 0.0), h = 4096.0 * sea_hash(i + c), q;
        vec2 g = vec2(floor(h) / 2048.0 - 1.0, 2.0 * fract(h) - 1.0);
        q = dot(g, d);
        sum += w * w * w * vec3(w * q, w * g - 8.0 * q * d);
    }
    return vec3(0.5 + 51.4 * sum.x, 20.35 * sum.yz);
}

// Ripples: waves from 9 m down to 16 cm that run in many directions around the wind's.  How many of them there are in a metre,
// east and north; how many pass by while the last of the waves above moves on by 256 of its lengths, a whole number, so that
// nothing jumps when that begins anew; where it begins.
const int RIPPLES = 39;
const vec4 ripple[RIPPLES] = vec4[](
    vec4(0.0744, 0.0266, 104.0, 0.103), vec4(-0.0083, 0.0832, 107.0, 0.155), vec4(0.0680, 0.0634, 113.0, 0.402),
    vec4(0.0918, -0.0012, 112.0, 0.800), vec4(0.0260, 0.0967, 117.0, 0.222), vec4(0.0957, 0.0545, 123.0, 0.277),
    vec4(0.1118, -0.0511, 130.0, 0.106), vec4(0.0755, 0.1078, 135.0, 0.927), vec4(0.1308, 0.0248, 135.0, 0.807),
    vec4(-0.0037, 0.1435, 141.0, 0.193), vec4(0.1286, 0.0986, 149.0, 0.627), vec4(0.1630, -0.0363, 152.0, 0.855),
    vec4(0.0623, 0.1657, 156.0, 0.087), vec4(0.1810, 0.0741, 164.0, 0.672), vec4(0.1751, -0.1424, 176.0, 0.178),
    vec4(0.1710, 0.1942, 189.0, 0.089), vec4(0.2827, 0.0006, 197.0, 0.865), vec4(0.0230, 0.3347, 215.0, 0.300),
    vec4(0.3110, 0.2007, 226.0, 0.572), vec4(0.3812, -0.1859, 242.0, 0.848), vec4(0.2291, 0.4475, 263.0, 0.414),
    vec4(0.5547, 0.1286, 280.0, 0.431), vec4(-0.1753, 0.6573, 306.0, 0.305), vec4(0.5417, 0.4869, 317.0, 0.043),
    vec4(0.8790, -0.1894, 352.0, 0.626), vec4(0.1806, 0.9867, 372.0, 0.535), vec4(1.0135, 0.4870, 393.0, 0.343),
    vec4(0.9194, -0.8030, 410.0, 0.196), vec4(0.8339, 1.2194, 451.0, 0.203), vec4(1.6506, 0.0607, 477.0, 0.276),
    vec4(-0.2927, 1.9184, 517.0, 0.747), vec4(1.8076, 1.2989, 553.0, 0.559), vec4(2.1560, -1.0570, 575.0, 0.101),
    vec4(0.9113, 2.8435, 641.0, 0.229), vec4(3.0500, 0.8952, 661.0, 0.615), vec4(-1.9118, 3.3183, 726.0, 0.331),
    vec4(2.9540, 3.2661, 779.0, 0.459), vec4(5.0174, -0.9362, 838.0, 0.697), vec4(-0.1248, 5.3530, 858.0, 0.955));

// xy: the slope of all of them together, z: how many a pixel does not show.  from: metres from the camera; ex, ey: what a pixel covers.
vec3 sea_ripples(vec2 from, vec2 bend, vec2 ex, vec2 ey) {
    const float TURN = 6.28319;
    float foot = dot(ex, ex) + dot(ey, ey), time = sea.drift[WAVES - 1].x / 256.0;
    vec2 slope = vec2(0.0);
    float lost = float(RIPPLES);
    for (int i = 0; i < RIPPLES; i++) {
        vec4 r = ripple[i];
        float a = dot(ex, r.xy), b = dot(ey, r.xy), size = 1.0 / dot(r.xy, r.xy);
        if (foot > 3.5 * size) break;                       // from here on they are all too short for a pixel
        float seen = exp(-17.8 * (a * a + b * b + 0.0625 * foot / size));
        lost -= seen * seen;
        vec2 group = 0.45 * vec2(-r.y, r.x) + 0.13 * r.xy;  // no crest is longer than two waves, or one sees straight lines that cross
        float t = TURN * (fract(dot(sea.eye.xy, r.xy) - time * r.z + r.w) + dot(from, r.xy) + 4.0 * dot(bend, r.xy) * sqrt(size));
        float g = TURN * (fract(dot(sea.eye.xy, group) - time * r.z / 16.0 + 7.0 * r.w) + dot(from, group));
        float c = cos(t) * (0.5 + 0.5 * cos(g));
        slope += r.xy * (sqrt(size) * c * seen * exp(seen * (sin(t) - 0.35)));      // crests are narrow, troughs wide
        from += r.xy * (0.026 * size * c);                  // it pushes all shorter ones to and fro, which bends them
    }
    return vec3(0.045 * slope, lost);
}

vec3 sea_sky(float up) {        // up: sine of the angle above the horizon
    return mix(sea.horizon.rgb, sea.high.rgb, smoothstep(0.0, 0.7071, up));
}

vec3 look(vec2 xy) { return vec3((xy - sea.ray.zw) * sea.ray.xy, 1.0); }    // through a place in the picture; 1 long ahead

// The colour that things go over to in the haze, looking along v (1 long).
vec3 haze_along(vec3 v) {
    float up = dot(v, sea.rise.xyz), at = clamp(up * 100.0 + float(HAZE_LOW), 0.0, float(HAZE) - 1.001);
    int i = int(at);
    vec3 c = mix(mix(sea.haze[i].rgb, sea.haze[i + 1].rgb, at - float(i)), sea.fog.rgb, smoothstep(0.09, 0.16, -up));
    return beside_sun(c, dot(v, sea.l_to.xyz), sea.shine.z, sea.high.rgb, sea.l_glow);
}

vec3 haze_there(vec2 xy) { return sea.reach.w > 0.0 ? haze_along(normalize(look(xy))) : sea.fog.rgb; }

// Foam lies on the water in a pattern that stays where it is, torn on every scale from 1.4 m down.
// p: where, in metres.  much: how much of it comes through there.  foot: metres one pixel covers; what is smaller than that no
// longer tears the foam but thins it.  x: much, torn: foam above 0.  y: how soft its edge has to be.  z: how much light falls on it.
vec3 sea_torn(vec2 p, float much, float foot) {
    const vec3 none = vec3(-1.0, 0.0, 1.0);
    float part = 0.306, wide = 1.4, lost = 0.0;
    vec2 tilt = vec2(0.0);
    for (int k = 0; k < 6; k++) {
        if (much + 1.1 * part + 0.35 * sqrt(lost) < 0.0) return none;       // finer tears will not bring it through
        float fine = 1.0 - smoothstep(0.8, 2.0, foot / wide);
        if (fine > 0.0) {
            vec3 n = part * fine * sea_noise(p / wide + 7.3 * float(k));
            much += n.x - 0.5 * part * fine;
            tilt += n.yz / wide;
        }
        lost += part * part * (1.0 - fine * fine);
        // the next one is turned, so that no grid shows
        p = vec2(0.8 * p.x - 0.6 * p.y, 0.8 * p.y + 0.6 * p.x);
        tilt = vec2(0.8 * tilt.x - 0.6 * tilt.y, 0.8 * tilt.y + 0.6 * tilt.x);
        part *= 0.8;
        wide *= 0.52;
    }
    float lee = 0.3 * (tilt.x + tilt.y);            // turned away from the light
    return vec3(much, 0.35 * sqrt(lost), 1.0 - 0.28 * lee / sqrt(1.0 + lee * lee));
}

// Whitecaps: foam comes through where the crests of several waves meet in a gust, breaks up into flecks and threads as they
// move on, and is gone seconds later.  crest: how high these waves stand here together, 0..1.
// x: how much foam, y: how much air is in the water around it, z: how much light falls on it.
const float BREAKS[WAVES] = float[](0.0, 0.0, 0.0, 0.08, 0.24, 0.40, 0.28, 0.0);    // each wave's share in the crests
vec3 sea_caps(vec2 at, float crest, float wind, float foot) {
    float gust = 0.6 * sea_noise(at / 31.0 + 5.0).x + 0.4 * sea_noise(at / 97.0 + 41.0).x;
    float much = crest + 0.35 * gust + 0.10 * wind - 1.145;
    if (much < -0.36) return vec3(0.0, 0.0, 1.0);
    vec2 dir = sea.wave[4].xy, p = vec2(dot(at, dir), 0.72 * dot(at, vec2(-dir.y, dir.x)));
    vec3 bend = sea_noise(p / 2.6 + 3.0), torn = sea_torn(p + vec2(0.9 * (bend.x - 0.5), 0.3 * bend.y), much, foot);
    float thin = smoothstep(-torn.y, 0.15 + torn.y, torn.x), thick = smoothstep(0.06 - torn.y, 0.34 + torn.y, torn.x);
    return vec3(0.4 * thin + 0.6 * thick, smoothstep(-0.10, 0.10, torn.x), torn.z);
}

// Foam where something has fallen in: a web of threads that are drawn outwards.  It spreads, tears and dissolves.
// from: metres from the camera; x: how much foam before it is torn, y: how much air is in the water below it.
vec2 sea_wound(vec2 from, float foot) {
    vec2 all = vec2(0.0);
    for (int i = 0; i < 16 && sea.w_mark[i].z > 0.0; i++) {
        vec4 m = sea.w_mark[i];
        vec2 p = from - m.xy;
        float r = length(p), own = floor(m.w), left = fract(m.w);
        if (r > 1.35 * m.z || left <= 0.0) continue;
        p += 2.2 * (vec2(sea_noise(p / 3.7 + own).x, sea_noise(p / 3.1 + own + 31.0).x) - 0.5);
        r = length(p);
        vec2 way = p / max(r, 1e-3);
        float d = r / (m.z * (0.78 + 0.34 * sea_noise(way * 1.9 + own * 3.3).x + 0.16 * sea_noise(way * 6.3 + own).x));
        if (d >= 1.0) continue;
        // cells that are drawn out from the middle, all around it without a seam: two patterns, each where its cells are neither
        // too narrow nor too wide
        float web = 0.0, sum = 0.0;
        for (int k = 0; k < 7; k++) {
            float ring = 1.6 * exp2(float(k)), near = 1.0 - min(abs(log2(max(r, 1.6) / ring)), 1.0);
            if (near <= 0.0) continue;
            vec2 q = way * (ring / 1.7) + way * (r - ring) / 3.8 + own * 1.7 + 17.0 * float(k);
            float cell = 1.0 - abs(2.0 * sea_noise(q).x - 1.0), fine = 1.0 - abs(2.0 * sea_noise(q * 2.3 + 9.0).x - 1.0);
            web += near * (0.55 * cell + 0.30 * fine + 0.15 * sea_noise(q * 5.1 + 3.0).x);
            sum += near;
        }
        web /= max(sum, 1e-3);
        float least = mix(0.58, 0.28, left) + 0.14 * d * d, foam = smoothstep(least, least + 0.46, web);
        foam *= 0.55 + 0.45 * smoothstep(0.35, 0.85, sea_noise(p / 5.5 + own * 2.3).x + 0.35 * (1.0 - d));     // here thick, there thin
        foam = mix(0.42 * (1.0 - d) + 0.12, foam, 1.0 - smoothstep(0.9, 3.5, foot));                // too far away to see the threads
        foam += (1.0 - foam) * smoothstep(0.55, 0.0, d) * smoothstep(0.35, 0.90, left) * (0.45 + 0.5 * web);     // and bubbles in the middle
        foam *= smoothstep(1.0, 0.82, d) * smoothstep(0.0, 0.30, left);
        all = max(all, vec2(foam, smoothstep(1.0, 0.35, d) * smoothstep(0.0, 0.6, left)));
    }
    return all;
}

// xy: screen position in the game's pixels.  Returns the colour of the water, and in w how
// much of it shows through the haze.
vec4 sea_color(vec2 xy) {
    vec3 s = vec3(xy, 1.0);
    float q = max(dot(sea.pq.xyz, s), 1e-7);
    vec2 from = vec2(dot(sea.px.xyz, s), dot(sea.py.xyz, s)) / q, at = sea.eye.xy + from;
    float far = length(vec3(from, sea.eye.z));
    vec3 view = vec3(-from, sea.eye.z) / far;
    // metres one pixel covers along and across the line of sight
    vec2 ex = (sea.px.xy - from.x * sea.pq.xy) / q, ey = (sea.py.xy - from.y * sea.pq.xy) / q;
    float foot = length(vec2(length(ex), length(ey))) / sea.view.z;
    vec2 slope = vec2(0.0);
    float rough = 0.0, crest = 0.5;
    vec3 big = sea_noise(at / 1700.0), small = sea_noise(at / 610.0 + 37.0), patches = 0.6 * big + 0.4 * small;     // stronger and weaker wind
    float wind = 0.55 + 0.9 * patches.x;
    vec2 bend = 0.05 * patches.yz, bent = vec2(0.0);
    for (int i = 0; i < WAVES - 1; i++) {
        vec2 dir = sea.wave[i].xy, side = vec2(-dir.y, dir.x), there = at + 4.0 / sea.wave[i].z * bend;     // longer waves bend the shorter ones: no grid shows
        vec2 p = vec2(dot(there, dir), dot(there, side) * 0.55) * sea.wave[i].z - sea.drift[i].xy;
        float seen = 1.0 - smoothstep(0.15, 0.6, foot * sea.wave[i].z), steep = i < 5 ? sea.wave[i].w * wind : 0.0;
        rough += steep * steep * (1.0 - seen * seen);
        if (seen <= 0.0) continue;
        vec3 n = sea_wave(p);
        vec2 way = dir * n.y + side * n.z * 0.55;
        bend += way * sea.wave[i].w;
        if (i < 5) bent += way * sea.wave[i].w;
        slope += way * steep * seen;
        crest += BREAKS[i] * (n.x - 0.5) * min(4.0 * seen, 1.0);
    }
    vec3 fine = sea_ripples(from + 12.0 * slope, bent, ex / sea.view.z, ey / sea.view.z);
    slope += wind * fine.xy;
    // a side that is turned away from the eye is hidden behind its own crest
    slope -= view.xy * max(dot(slope, view.xy) - 0.85 * view.z, 0.0) / max(dot(view.xy, view.xy), 0.001);
    vec3 normal = normalize(vec3(-slope, 1.0));
    // waves too small to see still tilt the water by this much (its square): it mirrors less at a flat angle, and higher parts of the sky
    float tilt = 0.03 + 0.35 * rough;
    float facing = max(dot(normal, view), 0.0);
    facing = sqrt(facing * facing + tilt);
    float mirror = 0.02 + 0.98 * pow(1.0 - min(facing, 1.0), 5.0);
    vec3 away = reflect(-view, normal);
    float up = abs(away.z);
    float sunny = past_clouds(vec3(from, -sea.eye.z), foot), bright = mix(sunny, 1.0, sea.l_shady.w);
    float direct = mix(sunny, smoothstep(1.0 - sea.l_cast.w, 1.0, sunny), sea.l_shady.w);      // clouds that close the sky hide the sun itself
    // light that has been in the water, brighter on the side of a wave that faces the open sky
    vec3 body = (sea.deep.rgb * (0.9 + 0.5 * patches.x) + 0.05 * sea.horizon.rgb + vec3(0.0, 0.016, 0.022))
              * clamp(1.0 + 1.1 * dot(slope, sea.wave[0].xy), 0.6, 1.6) * (0.6 + 0.4 * bright);
    // colours are for the screen; light itself, about their square, is what adds up
    vec3 sky = beside_sun(sea_sky(sqrt(up * up + tilt)), dot(vec3(away.xy, up), sea.shine.xyz), sea.shine.z, sea.high.rgb, sea.l_glow), c = mix(body * body, sky * sky, mirror);
    c *= 0.72 + 0.28 * bright;      // where the sun does not get to, a cloud is what the water mirrors
    if (sea.glow.w > 0.0) {
        // the sun: as much of it as there are waves, down to the smallest, that tilt so as to throw it here
        vec3 to = view + sea.shine.xyz;
        vec2 off = to.xy / max(to.z, 0.02) + slope;
        float wide = 2.0 * (0.0015 + 0.06 * rough + 0.00015 * wind * wind * fine.z), there = wide / ((wide + dot(off, off)) * (wide + dot(off, off)));
        float a = sqrt(wide), high = max(sea.shine.z, 0.02);
        float open = 0.5 * high / (high * mix(a, 1.0, view.z) + view.z * mix(a, 1.0, high));      // not hidden by other waves
        float much = 0.02 + 0.98 * pow(1.0 - clamp(dot(view, normalize(to)), 0.0, 1.0), 5.0);
        c = 1.0 - (1.0 - min(c, 1.0)) * exp(-0.24 * direct * sea.glow.w * sea.glow.rgb * much * open * there);
    }
    c = sqrt(c);
    float seen = 1.0 - smoothstep(1.0, 4.0, foot);
    vec3 cap = seen > 0.0 ? sea_caps(at, crest, wind, foot) : vec3(0.0);
    vec2 wound = sea.w_mark[0].z > 0.0 ? sea_wound(from, foot) : vec2(0.0);
    if (cap.x + cap.y + wound.x + wound.y > 0.0) {
        // foam is as white as the light on it: that of the sky and, where this is darker above than at the horizon, the sun's
        const vec3 grey = vec3(0.3, 0.6, 0.1);
        float day = dot(sea.horizon.rgb, grey), clear = clamp(1.6 - 1.6 * dot(sea.high.rgb, grey) / max(day, 0.01), 0.0, 1.0);
        vec3 white = 0.95 * sea.horizon.rgb + 0.8 * day * clear * sunny * sqrt(max(sea.shine.z, 0.0)) * vec3(1.0, 0.95, 0.85);
        // and bubbles in the water have some of its colour, unless it is nearly black
        float most = max(max(sea.deep.r, sea.deep.g), max(sea.deep.b, 1e-4));
        vec3 bubbles = white * mix(vec3(1.0), max(sea.deep.rgb / most, 0.6), 0.75 * min(most / 0.06, 1.0));
        c = mix(c, 0.6 * c + 0.3 * bubbles, 0.30 * seen * cap.y);
        c = mix(c, min(white * cap.z, 1.0), 0.92 * seen * cap.x);
        if (wound.x + wound.y > 0.0) {       // threads of bubbles in the water, and foam on the thickest of them
            vec3 torn = sea_torn(at, 0.95 * wound.x - 0.55 + 0.25 * smoothstep(0.0, 0.3, wound.y), foot);
            c = mix(c, 0.55 * c + 0.32 * bubbles, 0.55 * wound.y);
            c = mix(c, 0.60 * bubbles, 0.80 * smoothstep(-0.15 - torn.y, 0.20 + torn.y, torn.x));
            c = mix(c, min(0.92 * white * torn.z, 1.0), 0.90 * smoothstep(0.34 - torn.y, 0.76 + torn.y, torn.x));
        }
    }
    return vec4(c, clear_after(far));
}

// The water of a ground tile with its haze, as light.frag needs it.
vec3 sea_tile(vec2 xy, float z) {
    vec4 w = sea_color(xy);
    vec3 c = mix(haze_along(normalize(look(xy))), w.rgb, w.a);
    return sea.fog.rgb + (c - sea.fog.rgb) / haze_gain(z);
}
