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
        crest += BREAKS[i] * (n.x - 0.5) * min(4.0 * seen, 1.0);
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
    vec3 cap = seen > 0.0 ? sea_caps(at, crest, wind, foot) : vec3(0.0);
    vec2 wound = sea.w_mark[0].z > 0.0 ? sea_wound(from, foot) : vec2(0.0);
    if (cap.x + cap.y + wound.x + wound.y > 0.0) {
        // foam is as white as the light on it: that of the sky and, where this is darker above than at the horizon, the sun's
        const vec3 grey = vec3(0.3, 0.6, 0.1);
        float day = dot(sea.horizon.rgb, grey), clear = clamp(1.6 - 1.6 * dot(sea.high.rgb, grey) / max(day, 0.01), 0.0, 1.0);
        vec3 white = 0.95 * sea.horizon.rgb + 0.8 * day * clear * sqrt(max(sea.shine.z, 0.0)) * vec3(1.0, 0.95, 0.85);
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
