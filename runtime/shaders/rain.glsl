// Rain in the air, for light.frag.  A drop that flies past is seen as a thread of water, as long as its way
// while the picture is taken.  It has no light of its own, but shows what is behind it from a little nearer to
// where the rain comes from, and with it the light of all that is around: so it is pale over the dark sea and
// dark before a bright cloud, has a pale and a dark side with a thin rim of colours, and is nearly lost in an even
// sky.  That is measured in recordings of a modern flight game, as is that the threads are as long and as many at
// any speed.
// They lie in rings around the way they come: each ring is wider than the one before and has more of them,
// so that they are equally dense everywhere, up to RAIN_FAR metres away.
const float RAIN_LONG = 0.8, RAIN_ROOM = 2.0, RAIN_FAR = 11.0, RAIN_THICK = 1.7;    // metres; drops in a cubic metre

// Returns what it adds to the colours there.
vec3 rain_air(vec2 uv, vec3 here) {
    if (textureLod(depth, uv, 0.0).r > sea.g_area.z) return vec3(0.0);      // not in the cockpit
    vec3 v = vec3((uv / pc.area.xy * sea.g_area.xy - sea.g_lens.zw) / sea.g_lens.xy, 1.0);
    float pixel = 1.0 / (sea.g_lens.y * sea.view.z * length(v));            // radians
    v = normalize(v);
    float ahead = dot(v, sea.g_rain.xyz), side = dot(v, sea.g_fall.xyz), up = dot(v, cross(sea.g_rain.xyz, sea.g_fall.xyz));
    float fan = length(vec2(side, up)), turn = atan(up, side) / 6.2831853 + 0.5, best = 0.0;
    vec4 thread = vec4(0.0);        // where in it, -1 to 1 across; how thick, in pixels; two numbers of its own
    float ring = 0.62;
    for (int i = 0; i < 9 && ring < RAIN_FAR * fan; i++, ring *= 1.42) {
        const float SHARE = 0.75;
        float lanes = floor(2.2 * RAIN_THICK * RAIN_ROOM / SHARE * ring * ring + 1.0), y = turn * lanes, lane = floor(y);
        vec3 own = glass_hash(ivec3(int(lane), i, 611));
        float r = ring * (0.84 + 0.35 * own.x), z = (r * ahead / fan + sea.g_fall.w) / RAIN_ROOM + 37.0 * own.y, row = floor(z);
        vec3 h = glass_hash(ivec3(int(lane), int(row), 612 + i));
        if (h.z > SHARE * sea.g_rain.w) continue;
        float long_ = RAIN_LONG * (0.5 + 0.7 * h.y), along = ((z - row) * RAIN_ROOM - h.x * (RAIN_ROOM - long_)) / long_;
        if (along <= 0.0 || along >= 1.0) continue;
        float far = r / fan, wide = min((0.0021 + 0.0021 * own.z * own.z) / far, 0.0013) / pixel, half_ = max(wide, 0.55);
        float across = (y - lane - 0.3 - 0.4 * fract(h.y * 7.3)) / lanes * 6.2831853 * fan / pixel;
        if (fract(h.x * 9.1) < 0.4) across = abs(across) - half_ - 1.0 - 3.0 * fract(h.y * 23.0);          // some fall side by side
        float whole = (1.0 - smoothstep(half_ - 0.45, half_ + 0.45, abs(across))) * min(wide / 0.55, 1.0)
                    * smoothstep(0.0, 0.12, along) * smoothstep(1.0, 0.8, along) * smoothstep(RAIN_FAR, 0.6 * RAIN_FAR, far) * smoothstep(1.0, 3.2, far)
                    * (0.72 + 0.28 * sin(26.0 * along + 50.0 * h.x));
        if (whole <= best) continue;
        best = whole;
        thread = vec4(clamp(across / half_, -1.0, 1.0), wide, h.xy);
    }
    if (best <= 0.0) return vec3(0.0);
    vec3 nearer = sea.g_rain.xyz - v * ahead, beside = cross(v, nearer) / fan;
    nearer *= (0.0050 + 0.0050 * thread.z) / fan;
    vec2 to[3];
    for (int k = 0; k < 3; k++) {
        vec3 look = v + nearer * (0.9 + 0.1 * float(k)) + beside * (0.0030 * thread.x + 0.0009 * float(k - 1));
        to[k] = clamp((look.xy / look.z * sea.g_lens.xy + sea.g_lens.zw) / sea.g_area.xy * pc.area.xy, vec2(pc.left, 0.0) + 0.002, pc.area.xy - 0.002);
    }
    if (textureLod(depth, to[1], 0.0).r > sea.g_area.z) return vec3(0.0);
    vec3 there = vec3(textureLod(scene, to[0], 0.0).r, textureLod(scene, to[1], 0.0).g, textureLod(scene, to[2], 0.0).b);
    there = mix(there, 0.5 * (blurred(uv, 6.5) + blurred(0.5 * (pc.area.xy + vec2(pc.left, 0.0)), 8.0)), 0.45) * (0.88 + 0.26 * fract(thread.w * 17.0));
    return best * (there - here + 0.050 * thread.x * smoothstep(0.3, 1.3, thread.y));
}
