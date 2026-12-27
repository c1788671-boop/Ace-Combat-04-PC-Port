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
                            // ahead, the game's ground gives way to land.frag's; w: 1 when one haze lies over all
    vec4 shine, glow;       // direction to the sun: east, north, up; the colour of its reflection, w: how much of it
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
    vec4 g_up;              // upwards in the world
    vec4 g_oil;             // oil on it: how much, for how many seconds, a number of its own; w: 1 on the canopy
    // aircraft that were shot down (ps2_wreck.h): room for eight, each with eight pieces, seven cuts and twelve holes
    vec4 w_lens;            // 1 / focal lengths, middle of the picture
    vec4 w_piece[192];      // three for each piece: from the picture's axes in game units to the aircraft's in metres
    vec4 w_state[64];       // seconds since the hit, how sooty, a number of its own, glow of the fireball
    vec4 w_cut[168];        // three for each cut: its plane; along it, w: size of the teeth; x: middle, y: a number of its
                            // own, z: heat, below 0 while nothing is torn there
    vec4 w_hole[96];        // middle and radius
    vec4 w_mark[16];        // foam where something has fallen in: metres east and north of the camera, how far it reaches (0: no
                            // more of them), a number of its own and, behind the point, how much is left
} sea;

#define SKY sea.depth.z             // stored depth of the sky and beyond
const float CLEARER = 1.8;

// 1 / distance; stored depth is a straight line in it.
float nearness(float z) { return (z + sea.depth.y) / sea.depth.x; }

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

vec3 sea_sky(float up) {        // up: sine of the angle above the horizon
    return mix(sea.horizon.rgb, sea.high.rgb, smoothstep(0.0, 0.7071, up));
}

vec3 look(vec2 xy) { return vec3((xy - sea.ray.zw) * sea.ray.xy, 1.0); }    // through a place in the picture; 1 long ahead

// The colour that things go over to in the haze, looking along v (1 long).
vec3 haze_along(vec3 v) {
    float up = dot(v, sea.rise.xyz), at = clamp(up * 100.0 + float(HAZE_LOW), 0.0, float(HAZE) - 1.001);
    int i = int(at);
    return mix(mix(sea.haze[i].rgb, sea.haze[i + 1].rgb, at - float(i)), sea.fog.rgb, smoothstep(0.09, 0.16, -up));
}

// How much of the water at `at` is foam: on the steeper crests, where the wind is stronger.
// foot: metres one pixel covers; what is smaller than that fades instead of flashing.
float sea_foam(vec2 at, float wind, float foot) {
    vec2 dir = sea.wave[4].xy, side = vec2(-dir.y, dir.x);
    vec2 p = vec2(dot(at, dir) - 9.3 * sea.drift[4].x, dot(at, side));      // carried along with the waves
    float gust = sea_noise(vec2(p.x + 6.0 * sea.drift[4].x, 0.5 * p.y) / 12.0 + 11.0).x
               * (0.55 + 0.5 * sea_noise(vec2(p.x, 0.5 * p.y) / 47.0 + 5.0).x) * (0.75 + 0.35 * wind);
    if (gust < 0.50) return 0.0;
    // the outlines are bent, and turned out of the noise's own grid
    vec2 bend = vec2(sea_noise(p / 1.7 + 3.0).x, sea_noise(p / 2.3 + 19.0).x) - 0.5;
    vec2 b = p + 1.9 * bend;
    float crest = gust * sea_noise(vec2(0.94 * b.x + 0.34 * b.y, 0.45 * (0.94 * b.y - 0.34 * b.x)) / 3.1).x;
    float soft = 0.08 + 0.08 * min(foot, 2.0), foam = smoothstep(0.68 - soft, 0.68 + soft, crest);
    if (foam <= 0.0) return 0.0;
    // threads and holes, as far as they can be seen
    float fine = 1.0 - smoothstep(0.35, 1.1, foot);
    if (fine > 0.0) {
        vec2 c = vec2(0.8 * b.x - 0.6 * b.y, 0.8 * b.y + 0.6 * b.x);
        float lace = 1.0 - abs(2.0 * sea_noise(c / 1.5).x - 1.0);
        lace = 0.65 * lace + 0.35 * (1.0 - abs(2.0 * sea_noise(c.yx / 0.6 + 7.0).x - 1.0));
        foam *= mix(0.6, smoothstep(0.40, 0.95, lace + 0.3 * foam - 0.1), fine);
    }
    return 0.7 * foam;
}

// Foam where something has fallen in: a web of threads that are drawn outwards.  It spreads, tears and dissolves.
// from: metres from the camera; x: how much foam, y: how much air is in the water below it.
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
            vec2 q = way * (ring / 2.3) + way * (r - ring) / 4.6 + own * 1.7 + 17.0 * float(k);
            float cell = 1.0 - abs(2.0 * sea_noise(q).x - 1.0), fine = 1.0 - abs(2.0 * sea_noise(q * 2.3 + 9.0).x - 1.0);
            web += near * (0.55 * cell + 0.30 * fine + 0.15 * sea_noise(q * 5.1 + 3.0).x);
            sum += near;
        }
        web /= max(sum, 1e-3);
        float least = mix(0.74, 0.36, left) + 0.14 * d * d, foam = smoothstep(least, least + 0.46, web);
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
    float rough = 0.0, height = 0.0;
    vec3 patches = sea_noise(at / 1700.0) * 0.6 + sea_noise(at / 610.0 + 37.0) * 0.4;   // stronger and weaker wind
    float wind = 0.55 + 0.9 * patches.x;
    for (int i = 0; i < WAVES; i++) {
        vec2 dir = sea.wave[i].xy, side = vec2(-dir.y, dir.x);
        vec2 p = vec2(dot(at, dir), dot(at, side) * 0.55) * sea.wave[i].z - sea.drift[i].xy;
        float seen = 1.0 - smoothstep(0.15, 0.6, foot * sea.wave[i].z), steep = sea.wave[i].w * wind;
        rough += steep * steep * (1.0 - seen * seen);
        if (seen <= 0.0) continue;
        vec3 n = sea_noise(p);
        slope += (dir * n.y + side * n.z * 0.55) * steep * seen;
        height += (n.x - 0.5) * steep * seen;
    }
    if (foot < 0.6) for (int i = 0; i < 2; i++) {       // ripples of 1 m and 0.5 m, from close by
        float per = i == 0 ? 0.95 : 2.1, seen = 1.0 - smoothstep(0.15, 0.6, foot * per);
        if (seen <= 0.0) break;
        vec2 w = sea.wave[i + 3].xy, dir = vec2(0.8 * w.x - 0.6 * w.y, 0.8 * w.y + 0.6 * w.x), side = vec2(-dir.y, dir.x);
        vec3 n = sea_noise(vec2(dot(at, dir) * per - sea.drift[7].x * (i == 0 ? 1.4 : 2.1), dot(at, side) * 0.6 * per));
        slope += (dir * n.y + side * n.z * 0.6) * 0.065 * wind * seen;
    }
    vec3 normal = normalize(vec3(-slope, 1.0));
    float facing = max(dot(normal, view), 0.0);
    // waves too small to see still tilt the water: it mirrors less at a flat angle, and higher parts of the sky
    facing = sqrt(facing * facing + 0.35 * rough);
    float mirror = 0.02 + 0.98 * pow(1.0 - min(facing, 1.0), 5.0);
    float up = abs(reflect(-view, normal).z);
    // light that has been in the water, brighter on the side of a wave that faces the open sky
    vec3 body = (sea.deep.rgb * (0.9 + 0.5 * patches.x) + 0.05 * sea.horizon.rgb + vec3(0.0, 0.016, 0.022))
              * clamp(1.0 + 1.1 * dot(slope, sea.wave[0].xy), 0.6, 1.6);
    vec3 c = mix(body, sea_sky(sqrt(up * up + 0.35 * rough)), mirror);
    if (sea.glow.w > 0.0) {
        // the sun: as much of it as there are waves, down to the smallest, that tilt so as to throw it here,
        vec3 to = view + sea.shine.xyz, back = reflect(-view, normal);
        vec2 off = to.xy / max(to.z, 0.02) + slope;
        float some = 0.013 + 0.11 * rough;
        // and the bright sky around it
        float round = exp((dot(vec3(back.xy, abs(back.z)), sea.shine.xyz) - 1.0) / 0.05);
        // water mirrors less, the steeper one looks at it
        float much = mix(0.3, 1.0, smoothstep(0.2, 0.8, 1.0 - dot(view, normalize(to))));
        c = 1.0 - (1.0 - min(c, 1.0)) * exp(-sea.glow.w * much * sea.glow.rgb * (0.8 * exp(-0.5 * dot(off, off) / some) + 0.25 * round));
    }
    float seen = 1.0 - smoothstep(1.0, 4.0, foot);
    if (seen > 0.0) c += (sea.horizon.rgb - c) * seen * sea_foam(at, wind, foot);
    if (sea.w_mark[0].z > 0.0) {
        vec2 wound = sea_wound(from, foot);
        c = mix(c, 0.55 * c + 0.40 * sea.horizon.rgb * vec3(0.55, 0.95, 0.90), 0.55 * wound.y);
        c = mix(c, min(1.06 * sea.horizon.rgb + 0.04, 1.0), 0.92 * wound.x);
    }
    return vec4(c, clear_after(far));
}

// The water of a ground tile with its haze, as light.frag needs it.
vec3 sea_tile(vec2 xy, float z) {
    vec4 w = sea_color(xy);
    vec3 c = mix(haze_along(normalize(look(xy))), w.rgb, w.a);
    return sea.fog.rgb + (c - sea.fog.rgb) / haze_gain(z);
}
