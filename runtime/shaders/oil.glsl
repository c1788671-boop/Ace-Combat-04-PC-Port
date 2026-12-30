// Oil on the lens of the camera outside, or on the canopy, for light.frag: an aircraft broke apart close
// ahead, and this is where its oil went.  As in the flight game that is known for it, black splats are there all
// at once around the rim of the picture, out of focus and drawn out towards its middle, which stays free.
// Drops that lie close together have run into one.  They hold on for a second or two, their edges ruffled by the wind;
// then it blows them off, one after the other, ever faster and as long streaks.  Lengths are halves of the picture's height.
const float OIL_LANES = 11.0;

// What a drop at `at` does to a place: how near it is, counted together with its neighbours, and how large.
vec2 oil_round(vec2 p, vec2 at, float r) {
    vec2 q = (p - at) * vec2(0.72, 1.0);        // longer than wide
    float f = r * r / max(dot(q, q), 1e-6);
    return vec2(f, f * r);
}

// Where the rim of the picture is, seen from its middle.
float oil_rim(vec2 way) { return 1.0 / max(abs(way.x), abs(way.y)); }

// When a drop has come and when it goes: how large it is, how far it has been blown, and how much it is drawn out.
vec3 oil_life(float seconds, float early, float late) {
    float since = seconds - 0.09 * early, runs = max(since - 0.7 - 1.9 * late, 0.0);
    float far = 0.02 * since + 0.10 * runs + 0.30 * runs * runs;
    return vec3(mix(0.5, 1.0, smoothstep(0.0, 0.07, since)) * step(0.0, since) * (1.0 - smoothstep(0.45, 1.0, far)), far, smoothstep(0.0, 0.45, far));
}

// A large splat: a big drop at the rim, others that run into it, and small ones around.  Returns how deep
// inside of the oil the place is, below 0 outside.
float oil_splat(vec2 p, float wide, float much, int number, float seconds, float lane) {
    vec3 h = glass_hash(ivec3(int(lane), number, 501)), g = glass_hash(ivec3(int(lane), number, 502)), k = glass_hash(ivec3(int(lane), number, 503));
    if (h.z > 0.66 * much) return -1.0;
    vec3 life = oil_life(seconds, k.x, k.y);
    if (life.x <= 0.0) return -1.0;
    float turn = (lane + 0.5 + 0.44 * (h.x - 0.5)) / OIL_LANES * 6.2831853, size = mix(0.10, 0.25, g.x) * (0.6 + 0.4 * much);
    vec2 way = vec2(cos(turn), sin(turn)), c = way * oil_rim(way) * (mix(0.86, 1.04, h.y) + life.y) * vec2(wide, 1.0), out_ = normalize(c);
    vec2 q = vec2(-dot(p - c, out_), dot(p - c, vec2(-out_.y, out_.x))) / size;     // inwards, and across
    q /= vec2(1.0 + (q.x > 0.0 ? 3.6 : 0.3) * life.z, 1.0 - 0.45 * life.z);         // most of it runs ahead, a thread hangs behind
    if (dot(q, q) > 9.0) return -1.0;
    vec2 bent = mat2(0.80, 0.60, -0.60, 0.80) * (q + vec2(1.1 * seconds, 0.0));     // the wind ruffles it
    q += 0.36 * (vec2(sea_noise(bent * 1.4 + 40.0 * g.yz).x, sea_noise(bent.yx * 1.4 + 40.0 * g.zy + 9.0).x) - 0.5)
       + 0.17 * (vec2(sea_noise(bent * 4.1 + 40.0 * g.zy).x, sea_noise(bent.yx * 4.1 + 40.0 * g.yz + 9.0).x) - 0.5);
    float side = k.z < 0.5 ? -1.0 : 1.0;
    vec2 tip = vec2(1.0 + 0.7 * g.y, (0.7 * g.z - 0.35) * side), other = vec2(0.55 + 0.7 * k.y, (0.55 + 0.4 * h.y) * side);
    vec2 sum = oil_round(q, vec2(0.0), 0.50) + oil_round(q, vec2(-0.40, 0.45 * side), 0.38) + oil_round(q, vec2(-0.30, -0.42 * side), 0.30)
             + oil_round(q, 0.45 * tip, 0.27) + oil_round(q, 0.78 * tip, 0.14) + oil_round(q, tip, 0.055)
             + oil_round(q, 0.55 * other, 0.20) + oil_round(q, other, 0.10)
             + oil_round(q, vec2(0.9 + 0.8 * g.x, (0.3 - 1.0 * h.y) * side), 0.075) + oil_round(q, vec2(1.1 + 0.9 * k.x, (0.8 * g.y - 0.2) * side), 0.05);
    return size * (sum.y / sum.x * (1.0 - inversesqrt(sum.x)) - 0.5 * (1.0 - life.x));
}

// The small ones: pointed at both ends, a few of them round.
float oil_drops(vec2 p, float wide, float much, int number, float seconds) {
    float best = -1.0;
    for (int i = 0; i < 4; i++) {
        float lanes = 26.0 + 5.0 * float(i & 1), lane = floor(mod(atan(p.y, p.x / wide) / 6.2831853 * lanes + 0.37 * float(i), lanes));
        ivec3 c = ivec3(int(lane), number, 511 + 3 * i);
        vec3 h = glass_hash(c), g = glass_hash(c + ivec3(0, 0, 1)), k = glass_hash(c + ivec3(0, 0, 2));
        if (h.z > much * (0.16 + 0.11 * float(i))) continue;
        vec3 life = oil_life(seconds, k.x, 0.8 * k.y);
        if (life.x <= 0.0) continue;
        float turn = (lane - 0.37 * float(i) + 0.5 + 0.5 * (h.x - 0.5)) / lanes * 6.2831853;
        vec2 way = vec2(cos(turn), sin(turn)), at = way * oil_rim(way) * (0.62 + 0.115 * float(i) + 0.10 * h.y + life.y) * vec2(wide, 1.0), out_ = normalize(at);
        vec2 q = vec2(dot(p - at, out_), dot(p - at, vec2(-out_.y, out_.x)));
        q.y += 0.18 * (g.z - 0.5) * q.x;
        float long_ = mix(0.026, 0.080, g.x * g.x), thick = long_ * (k.z < 0.22 ? 0.55 : mix(0.15, 0.30, g.y)) * life.x * (1.0 - 0.4 * life.z), u = q.x / (long_ * (1.0 + (q.x < 0.0 ? 6.0 : 0.5) * life.z));
        if (abs(u) >= 1.3) continue;
        float in_ = 1.0 - u * u;
        best = max(best, thick * (in_ > 0.0 ? (k.z < 0.22 ? sqrt(in_) : in_) * (1.0 - 0.45 * u * (g.z - 0.3)) : 2.0 * in_) - abs(q.y));
    }
    return best;
}

// The picture `c` behind it.
vec3 oil_before(vec3 c, vec2 uv) {
    vec2 all = pc.area.xy - vec2(pc.left, 0.0), size = vec2(textureSize(scene, 0)) * all;
    float wide = pc.area.z * size.x / size.y, soft = max(0.0095, 2.0 / size.y);
    vec2 p = (2.0 * (uv - vec2(pc.left, 0.0)) / all - 1.0) * vec2(wide, 1.0);
    float out_ = dot(p / vec2(wide, 1.0), p / vec2(wide, 1.0));
    if (out_ < 0.20) return c;
    if (sea.g_oil.w > 0.0) {        // on the canopy it stays where it is when the pilot looks around
        if (textureLod(depth, uv, 0.0).r > sea.g_area.z) return c;      // the cockpit
        vec3 v = normalize(vec3((uv / pc.area.xy * sea.g_area.xy - sea.g_lens.zw) / sea.g_lens.xy, 1.0));
        const vec2 LOW = vec2(0.9249, 0.3802);                          // as in glass_water
        vec3 nose = LOW.x * sea.wind.xyz + LOW.y * sea.over.xyz, up = LOW.x * sea.over.xyz - LOW.y * sea.wind.xyz;
        vec2 to = vec2(dot(v, sea.side.xyz), -dot(v, up));
        p = to / max(length(to), 1e-5) * acos(clamp(dot(v, nose), -1.0, 1.0)) / atan(0.5 * sea.g_area.y / sea.g_lens.y);
    }
    int number = int(sea.g_oil.z);
    float in_ = oil_drops(p, wide, sea.g_oil.x, number, sea.g_oil.y), lane = floor(atan(p.y, p.x / wide) / 6.2831853 * OIL_LANES - 0.5);
    for (int i = 0; i < 2; i++) in_ = max(in_, oil_splat(p, wide, sea.g_oil.x, number, sea.g_oil.y, mod(lane + float(i), OIL_LANES)));
    in_ -= 0.12 * smoothstep(0.46, 0.20, out_);     // a streak gets thinner towards the middle
    if (in_ <= -soft) return c;
    // where it is thin it lets a little brown light through
    vec3 through = mix(vec3(0.20, 0.10, 0.075), vec3(0.010, 0.008, 0.008), smoothstep(0.0, 0.020, in_));
    return c * mix(vec3(1.0), through, smoothstep(-soft, soft, in_));
}
