// Water on the canopy, for light.frag.  The drops are placed by the direction they are seen
// in from the seat, in axes fixed to the aircraft: the wind meets the glass at one point
// below the nose and runs away from it on all sides, so up the windscreen and back overhead.
// Nothing is remembered from picture to picture but how wet the glass is and how far the
// wind has pushed the water.
vec3 glass_hash(ivec2 p) {
    uvec2 q = uvec2(p & 65535) * uvec2(1597334673u, 3812015801u);
    uint n = (q.x ^ q.y) * 1597334673u;
    n ^= n >> 15;
    uvec3 m = uvec3(n, n * 2246822519u, n * 3266489917u);
    return vec3((m ^ (m >> 16)) & 65535u) / 65535.0;
}

// Drops side by side in lanes.  at: along the wind, and across it, in radians; fan: how wide a
// radian across is there; tail: how much of the gap behind a drop it leaves wet.  Keeps in `best` the place inside the drop (-1 to 1) and its size.
void drops_in(vec2 at, float fan, float lanes, float gap, float size, float pace, float wet, float tail, float salt, float pixel, inout vec4 best) {
    float lane = floor(at.y * lanes / 6.2831853);
    vec3 own = glass_hash(ivec2(int(lane) + 7, int(salt)));
    float s = at.x / gap + own.x * 61.0 - sea.side.w * pace * (0.45 + 1.1 * own.y) / gap, row = floor(s);
    vec3 h = glass_hash(ivec2(int(lane) * 3 + int(salt) * 131, int(row)));
    float here = smoothstep(h.z * 0.92, h.z * 0.92 + 0.12, wet);        // drops come and go one by one
    if (here <= 0.0) return;
    float r = size * (0.35 + 0.65 * h.x * h.x) * here, wide = 6.2831853 / lanes * fan;
    vec2 p = vec2((s - row - 0.5 - 0.35 * tail - 0.3 * (1.0 - 0.7 * tail) * (h.y - 0.5)) * gap,
                  (at.y * lanes / 6.2831853 - lane - 0.5) * wide - (h.x - 0.5) * max(wide - 2.2 * r, 0.0));
    float back = -p.x / (gap * tail * (0.35 + 0.35 * h.y) + 1e-6);      // 0 at the drop, 1 at the end of its trail
    if (back > 0.0 && back < 1.0 && best.w == 0.0) {
        float half_wide = r * 0.7 * (1.0 - 0.6 * back) * (0.75 + 0.25 * sin(p.x * 900.0 + h.z * 40.0)), y = p.y / half_wide;
        if (abs(y) < 1.0) best = vec4(0.0, y, 0.8 * (1.0 - back) * here * (1.0 - smoothstep(1.0 - min(1.5 * pixel / half_wide, 0.9), 1.0, abs(y))), 1e-6);
    }
    float pull = 1.0 + sea.over.w * (0.35 + 1.1 * pace);                // the wind draws a drop out behind
    p.x /= p.x < 0.0 ? pull * 1.35 : pull * 0.85;
    p /= r;
    float d = dot(p, p);
    if (d < 1.0 && r > best.w) best = vec4(p, 1.0 - smoothstep(1.0 - min(2.5 * pixel / r, 0.9), 1.0, d), r);
}

// Moves uv to what is seen through the water there.  Returns how much light is lost in
// x and what is added in yzw.
vec4 glass_water(inout vec2 uv) {
    if (textureLod(depth, uv, 0.0).r > sea.g_area.z) return vec4(0.0);  // the cockpit
    vec2 xy = uv / pc.area.xy * sea.g_area.xy;
    vec3 v = normalize(vec3((xy - sea.g_lens.zw) / sea.g_lens.xy, 1.0));
    float ahead = dot(v, sea.wind.xyz), side = dot(v, sea.side.xyz), over = dot(v, sea.over.xyz);
    float fan = max(length(vec2(side, over)), 0.05), wet = sea.wind.w;
    vec2 at = vec2(acos(clamp(ahead, -1.0, 1.0)), atan(side, over) + 3.1415927);
    float pixel = 1.0 / (sea.g_lens.y * sea.view.z);
    vec4 drop = vec4(0.0);
    drops_in(at, fan, 420.0, 0.016, 0.0050, 0.12, wet * 0.80, 0.0, 1.0, pixel, drop);
    drops_in(at, fan, 250.0, 0.030, 0.0078, 0.40, wet * 0.60, 0.0, 2.0, pixel, drop);
    drops_in(at + vec2(0.0, 0.011 * sin(at.x * 23.0)), fan, 150.0, 0.200, 0.0100, 1.0, wet * 0.85, 1.0, 3.0, pixel, drop);
    if (drop.z <= 0.0) return vec4(0.0);
    // the directions along and across the wind there
    vec3 across = (sea.side.xyz * over - sea.over.xyz * side) / fan, along = cross(across, v);
    if (dot(along, sea.wind.xyz) > 0.0) along = -along;
    // a drop is a lens: the world upside down, squeezed at its edge
    vec2 p = drop.xy;
    float edge = dot(p, p);
    vec3 look = v - (along * p.x + across * p.y) * (0.05 + 0.22 * edge) * drop.z;
    vec2 to = (look.xy / look.z * sea.g_lens.xy + sea.g_lens.zw) / sea.g_area.xy * pc.area.xy;
    to = clamp(to, vec2(0.002), pc.area.xy - 0.002);
    if (textureLod(depth, to, 0.0).r <= sea.g_area.z) uv = to;
    vec3 n = normalize(along * p.x + across * p.y - v * sqrt(max(1.0 - edge, 0.02)));
    float glint = pow(max(dot(reflect(v, n), sea.g_sun.xyz), 0.0), 40.0) * sea.g_sun.w;

    return drop.z * vec4(0.30 * edge * edge, vec3(0.55 * glint));
}
