// Modern sea and haze, shared by gs.frag (water in the ground tiles), sea.frag (the
// sea beyond them) and light.frag.  Lengths are metres; ps2_sea.c solves the camera
// from the frame's own geometry.
const int WAVES = 8;
layout(set = 2, binding = 0) uniform Sea {
    vec4 px, py, pq;        // screen position (x, y, 1) to metres east and north of the camera, times q; and to q
    vec4 eye;               // where the camera is over the sea; z: height above it; w: 1 when solved
    vec4 horizon, high, deep;   // colours: sky at the horizon, sky 45 degrees up, looking down into the water
    vec4 fog;               // the game's fog colour; w: 1 when the fog is known
    vec4 view;              // xy: fog amount = x * distance in game units + y; z: internal resolution; w: how much of the map is sea
    vec4 wave[WAVES];       // direction, 1 / wavelength, slope
    vec4 drift[WAVES];      // xy: how far the wave has moved, in wavelengths
    vec4 depth;             // stored depth = x / distance - y; z: where the sky begins
    // light on aircraft (ps2_craft.h), directions in the camera's axes: right, down, ahead
    vec4 lens;              // 1 / focal lengths, middle of the picture
    vec4 sun, up;           // w: how much a unit is in the shadow map; 1 when there is one
    vec4 sunlight, above, below;        // colours of the light
    vec4 c_sky, c_line, c_ground;       // colours that are mirrored
    vec4 map[3];            // position to place in the shadow map
    // water on the canopy (ps2_cloud.h), directions in the camera's axes too
    vec4 wind, side, over;  // against the wind, and across it; w: how wet, how far the water has run, the wind's strength
    vec4 g_lens, g_sun;     // focal lengths and middle; direction to the sun, w: how much of it arrives
    vec4 g_area;            // the picture's size in the game's pixels; z: stored depth of the cockpit
} sea;

#define SKY sea.depth.z             // stored depth of the sky and beyond
const float CLEARER = 1.8;

// 1 / distance; stored depth is a straight line in it.
float nearness(float z) { return (z + sea.depth.y) / sea.depth.x; }

float fog_at(float z) { return sea.fog.w * clamp(sea.view.x / nearness(z) + sea.view.y, 0.0, 0.98); }

// light.frag thins the haze: distances from the fog colour grow by this much
float haze_gain(float z) {
    if (z <= SKY) return 1.0;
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
    // whitecaps on the steeper crests, where the wind is stronger; too small to see far away
    float seen = 1.0 - smoothstep(1.0, 5.0, foot);
    if (seen > 0.0) {
        vec2 dir = sea.wave[4].xy, side = vec2(-dir.y, dir.x);
        vec2 p = vec2(dot(at, dir), dot(at, side) * 0.5);
        float crest = sea_noise(p / 3.1 - sea.drift[4].xy * 3.0).x * sea_noise(p / 12.0 - sea.drift[4].xy * 0.9 + 11.0).x
                    * (0.55 + 0.5 * sea_noise(p / 47.0 + 5.0).x) * (0.75 + 0.35 * wind);
        c += (sea.horizon.rgb - c) * 0.8 * seen * smoothstep(0.52, 0.70, crest);
    }
    return vec4(c, exp(-pow(far / 18000.0, 1.4)));
}

// The water of a ground tile with its haze, as light.frag needs it.
vec3 sea_tile(vec2 xy, float z) {
    vec4 w = sea_color(xy);
    vec3 s = vec3(xy, 1.0);
    float down = sea.eye.z * max(dot(sea.pq.xyz, s), 1e-7) * 4.92;      // about the sine of the angle below the horizon
    vec3 haze = mix(sea.horizon.rgb, sea.fog.rgb, smoothstep(0.0, 0.17, down)), c = mix(haze, w.rgb, w.a);
    return sea.fog.rgb + (c - sea.fog.rgb) / haze_gain(z);
}
