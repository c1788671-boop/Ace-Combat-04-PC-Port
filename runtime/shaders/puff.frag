#version 450
#extension GL_GOOGLE_include_directive : require
// Fire that turns into smoke, oil and sparks around a wreck, and what it throws up where it comes down (ps2_wreck.c).
layout(location = 0) flat in vec3 v_a;          // smoke: the middle of a round body, and in b half of its length
layout(location = 1) flat in vec3 v_b;          // others: both ends
layout(location = 2) flat in vec2 v_round;
layout(location = 3) flat in vec3 v_state;      // heat, how solid, seconds; of a spark: how far out of focus
layout(location = 4) flat in uvec2 v_what;      // a number of its own; 0 smoke, 1 oil, 2 a spark, 3 a spike, 4 a flame, 5 a strand of oil, 6 light
layout(location = 0) out vec4 out_color;
layout(location = 0, index = 1) out vec4 out_hides;     // how much of what is behind it this takes away
layout(set = 0, binding = 0) uniform sampler2D solid;   // the scene's depth
layout(set = 1, binding = 0) uniform sampler3D noise;   // r: billows, gba: finer and finer cells
layout(set = 3, binding = 0) uniform sampler2D way;     // how far one sees into the clouds
layout(set = 4, binding = 0) uniform sampler2D clouds;
layout(push_constant) uniform PC {
    vec4 target;    // 2 / size of the target, its pixels for one of the game's
    vec4 lens;      // focal lengths, middle of the picture
    vec4 right, down, ahead;    // the picture's axes in the world
    vec4 sun;       // direction to the sun: right, down, ahead; w: how bright the day is
} pc;
#include "sea.glsl"
#include "cloud_way.glsl"

vec4 before;        // from clouds_before

// What is left of a colour from so far away.
vec3 through_haze(vec3 col, vec3 dir, float far, float ahead) {
    if (sea.reach.w > 0.0) return mix(haze_along(dir), col, clear_after(far));
    return mix(sea.fog.rgb, col, 1.0 - sea.fog.w * clamp(sea.view.x * 4.92 * ahead + sea.view.y, 0.0, 0.98));
}

vec3 to_world(vec3 v) { return pc.right.xyz * v.x + pc.down.xyz * v.y + pc.ahead.xyz * v.z; }

// Fire by how hot it is: from dark red to nearly white.
vec3 fire(float hot) {
    vec3 c = mix(vec3(0.34, 0.035, 0.02), vec3(0.84, 0.21, 0.08), smoothstep(0.02, 0.26, hot));
    c = mix(c, vec3(0.97, 0.46, 0.20), smoothstep(0.20, 0.44, hot));
    c = mix(c, vec3(1.0, 0.74, 0.42), smoothstep(0.40, 0.64, hot));
    c = mix(c, vec3(1.0, 0.92, 0.72), smoothstep(0.60, 0.82, hot));
    return mix(c, vec3(1.0, 0.99, 0.93), smoothstep(0.80, 1.0, hot));
}

// What bits 25 and 26 of its number say: 0 soot or oil, 1 water, 2 earth, whose colour comes with it.  Bit 24 then says that
// there is a fire beside it.
uint made() { return v_what.x >> 25 & 3u; }

// Spray in this light, or earth of this colour: light 0 in the shade, 1 where the sun falls on it.
vec3 thrown_up(float light, float colour, float seconds) {
    vec3 sky = dot(sea.horizon.rgb, vec3(1.0)) > 0.02 ? sea.horizon.rgb : vec3(0.60, 0.65, 0.70) * pc.sun.w;
    uint of = uint(colour);
    vec3 c = made() == 2u ? vec3(of & 255u, of >> 8 & 255u, of >> 16 & 255u) / 255.0 * mix(0.76, 1.30, light)
           : mix(0.74 * sky + vec3(0.0, 0.01, 0.015) * pc.sun.w, min(0.95 * sky + vec3(0.42, 0.415, 0.40) * pc.sun.w, 0.97), light);
    if ((v_what.x >> 24 & 1u) == 1u) c += (1.0 - c) * vec3(0.95, 0.42, 0.15) * (made() == 2u ? 0.28 : 0.45) * exp(-seconds / 0.45) * (1.0 - 0.6 * light);
    return min(c, 1.0);
}

vec4 smoke(vec3 v, float behind) {
    float len = max(length(v_b), 1e-4), r = v_round.x, squeeze = r / len - 1.0;
    vec3 k = v_b / len;
    vec3 dv = (v + k * dot(v, k) * squeeze) / r, dc = (v_a + k * dot(v_a, k) * squeeze) / r;    // where it is a ball
    float vv = dot(dv, dv), mid = dot(dv, dc) / vv;
    vec3 q = dv * mid - dc;
    float d2 = dot(q, q);
    vec3 own = vec3(v_what.x & 255u, v_what.x >> 8 & 255u, v_what.x >> 16 & 255u) / 41.0;
    bool trail = made() == 0u && (v_what.x >> 24 & 1u) == 1u;
    if (!trail) {       // a burst is never quite round
        float dent = textureLod(noise, to_world(q / sqrt(max(d2, 1e-6))) * 0.21 + own.zxy, 0.0).r;
        d2 /= pow(0.70 + 0.30 * smoothstep(0.36, 0.66, dent), 2.0);
    }
    if (d2 >= 1.0) discard;
    float half_ = sqrt((1.0 - d2) / vv), from = max(mid - half_, 0.3), to = min(mid + half_, behind);
    if (from >= to) discard;
    // Smoke that is close by is thinned out (ps2_wreck.c), but fire would look like coloured glass: it is torn open instead
    bool wet = made() != 0u;                        // or dusty
    float here = smoothstep(0.5, 3.0 + r, v_a.z), fiery = trail || wet ? 0.0 : smoothstep(0.02, 0.10, v_state.x), torn = (1.0 - here) * fiery;
    if (torn > 0.8) discard;                        // nothing would be left of it
    float part = (to - from) / mix(2.0 * half_, mid + half_ - from, fiery), thick = 1.0 - d2;
    // its folds are fixed to it and do not turn with the camera
    vec3 near = dv * mix(from, min(mid, to), 0.35) - dc;
    float drawn = max(len / (2.0 * r), 1.0) * (wet ? 0.55 : 1.0);       // in a long body they are no longer than twice their width; in a jet twice that
    if (!trail) drawn = mix(1.0, drawn, smoothstep(0.10, 0.40, length(cross(k, v)) / length(v)));       // one that flies at the camera is round, or they would lie around its middle as rings
    vec3 at = to_world(near + k * dot(near, k) * (drawn - 1.0)) * 0.27 + own + vec3(0.0, 0.0, -0.06 * v_state.z);
    // of folds that are finer than the pixels only their mean is seen
    vec3 fine = smoothstep(vec3(0.8, 1.6, 3.0), vec3(2.4, 5.0, 10.0), vec3(r * pc.lens.y * pc.target.z / v_a.z));
    float big = mix(0.54, textureLod(noise, at, 0.0).r, fine.x), small = mix(0.54, textureLod(noise, at * 2.3 + 0.37, 0.0).r, fine.y);
    // A trail is soft from the beginning, and the longer it hangs the more of it is lost in the air: the fine folds first
    float old = trail ? smoothstep(0.15, 1.1, v_state.z) : smoothstep(0.4, 2.6, v_state.z), soft = trail ? 0.35 + 0.65 * smoothstep(0.0, 0.7, v_state.z) : 0.0;
    float grain = 0.48;
    if (soft < 1.0) {
        grain = mix(0.48, dot(textureLod(noise, at * 4.1 + 0.71, 0.0).gba, vec3(0.5, 0.3, 0.2)), fine.z);
        if (r > 0.02 * v_a.z) grain = mix(grain, dot(textureLod(noise, at * 11.3 + 0.13, 0.0).gba, vec3(0.5, 0.3, 0.2)), 0.45);     // close by there is more to see
    }
    // the outline is eaten away where the folds are deep
    float folds = dot(vec3(big, small, grain), mix(vec3(0.44, 0.30, 0.26), vec3(0.63, 0.37, 0.0), soft));
    float body = thick - mix(2.7, 1.7 + 1.3 * old, soft) * (0.66 - folds) * (1.0 - 0.45 * thick) * (1.0 + 1.6 * torn)
               - 0.35 * torn - smoothstep(0.5, 0.05, here) * min(4.0 * fiery, 1.0);
    float cover = smoothstep(0.02, max(mix(wet ? 0.62 : 0.30, 0.95, old), mix(0.30, 1.10, soft)), body);       // later it is only haze at its edges
    float left = exp(-mix(5.0, 3.4, old) * v_state.y * pow(max(here, 0.08), -fiery) * cover * part);
    if (left > 0.996) discard;
    vec3 sun = to_world(pc.sun.xyz);
    float lit = 0.9 * (big - mix(0.54, textureLod(noise, at + sun * 0.07, 0.0).r, fine.x));
    if (soft < 1.0) lit += (0.6 - 0.6 * soft) * (small - mix(0.54, textureLod(noise, at * 2.3 + 0.37 + sun * 0.10, 0.0).r, fine.y));
    float light = clamp(0.34 + 0.34 * dot(normalize(near), pc.sun.xyz) + lit + 0.9 * (folds - 0.52), 0.0, 1.0);
    light *= 1.0 - 0.25 * soft;
    vec3 col = wet ? thrown_up(light, v_state.x, v_state.z)
             : mix(vec3(0.026, 0.024, 0.026) + vec3(0.125, 0.118, 0.116) * soft * old, vec3(0.36, 0.335, 0.32), light * light) * pc.sun.w;     // thin smoke is grey
    // it cools from outside: the lumps first are soot, and in the cracks between them the fire is seen longest
    float young = wet ? 0.0 : v_state.x, hot = 0.0;
    if (young > (trail ? 0.2 : 0.03)) {
        vec3 bend = vec3(small - 0.54, big - 0.54, 0.54 - small);       // torn by the air, or they would be round cells
        vec3 cells = textureLod(noise, at * 3.6 + 0.71 + 0.6 * bend, 0.0).gba, finer = textureLod(noise, at * 9.7 + 0.29 + 0.9 * bend.zxy + 0.25 * cells, 0.0).gba;
        float rim = 1.0 - thick;
        if (trail) {
            float soot = 0.24 * small + 0.18 * big + 0.26 * dot(cells, vec3(0.55, 0.30, 0.15)) + 0.17 * dot(finer, vec3(0.50, 0.30, 0.20)) + 0.15 * grain;
            soot = smoothstep(0.33, 0.63, mix(0.44, soot, fine.y));
            float cold = min(1.0 - young + mix(0.60 * rim * rim, 0.34 * rim, smoothstep(0.04, 0.3, 1.0 - young)), 1.0);
            hot = clamp(1.12 - 0.56 * cold - 0.80 * smoothstep(0.38, 0.85, cold) - max(0.12 + 1.05 * smoothstep(0.0, 0.50, cold), 0.62) * soot, 0.0, 1.0);
        } else {    // lumps that are white where they are thick, orange and red towards the dark gaps between them
            float lump = 0.46 * big + 0.28 * small + 0.16 * dot(cells, vec3(0.55, 0.30, 0.15)) + 0.10 * dot(finer, vec3(0.50, 0.30, 0.20));
            float least = 0.16 * smoothstep(0.35, 0.15, v_state.z);     // at first there is no soot
            hot = clamp(1.40 * young - 0.34 + 5.0 * (lump - 0.50) - 0.60 * rim * rim, least, 1.0);
        }
    }
    col = mix(col, fire(hot), smoothstep(0.0, 0.12, hot));
    float ahead = 0.5 * (from + to);
    col = through_haze(col, normalize(v), ahead * length(v), ahead);
    return vec4(col, 1.0) * (1.0 - left) * v_round.y;
}

// Where the line of sight passes a line from a to b: s along it, t ahead.  Returns s for the endless line.
float pass(vec3 v, out float s, out float t) {
    vec3 u = v_b - v_a;
    float vv = dot(v, v), uu = dot(u, u), uv = dot(u, v), va = dot(v, v_a), ua = dot(u, v_a), den = vv * uu - uv * uv;
    float all = den > 1e-9 ? (uv * va - vv * ua) / den : 0.0;
    s = clamp(all, 0.0, 1.0);
    t = max(dot(v, v_a + u * s) / vv, 0.05);
    return all;
}

// Oil, soot and splinters thrown out of an explosion: a splash that is drawn out, ragged, and falls apart from its tip.
vec4 spike(vec3 v, float behind) {
    float s, t, all = pass(v, s, t);
    float near = smoothstep(1.0, 16.0, t);          // close by it would be a black wedge
    if (t > behind || all != s || near < 0.004) discard;
    vec3 u = v_b - v_a, o = v * t - (v_a + u * s), side = normalize(cross(u, v) + 1e-6);
    float own = float(v_what.x & 1023u), torn = v_state.x, y = dot(o, side) / v_round.x;
    y += (sea_noise(vec2(s * 2.3 + own, 3.7)).x - 0.5) * 1.1 * s;                               // it is not quite straight
    float broad = 0.30 + 0.45 * sea_noise(vec2(own, 9.1)).x;
    float wide = broad * smoothstep(-0.02, 0.30, s) * pow(max(1.0 - s, 0.0), 0.85) * 1.5;
    if (abs(y) > 2.25 * wide) discard;              // however ragged it is, nothing of it is there
    vec2 at = vec2(y * 2.4 + own * 1.7, s * 3.2 + own);
    float rags = 0.55 * sea_noise(at).x + 0.30 * sea_noise(at * vec2(2.6, 2.9) + 5.0).x + 0.15 * sea_noise(at * vec2(5.9, 7.7) + 1.0).x;
    vec2 fibre = vec2(y * 5.5 + own * 2.3, s * 1.7 + own * 0.7);
    rags = mix(rags, 0.60 * sea_noise(fibre).x + 0.40 * sea_noise(fibre * vec2(2.7, 2.2) + 3.0).x, 0.55);
    float torn_ = 0.65 * sea_noise(vec2(y * 8.0 + own * 1.9, s * 2.6 + own)).x + 0.35 * sea_noise(vec2(y * 19.0 + own, s * 6.1)).x;
    float rough = 0.6 * sea_noise(vec2(y * 6.0 + own, s * 24.0 + own * 1.3)).x + 0.4 * sea_noise(vec2(y * 15.0, s * 57.0 + own)).x;
    float body = wide * (0.10 + 1.95 * rags) - abs(y) - (0.10 + 0.75 * s) * smoothstep(0.60, 0.36, torn_) - 0.55 * wide * (rough - 0.35);    // towards its end it frays
    float crumbs = sea_noise(vec2(y * 7.0 + own * 3.1, s * 17.0 + own)).x;                      // what it falls into
    body -= 0.55 * smoothstep(0.15, 1.0, 0.55 * s + 0.75 * torn) * crumbs * (0.35 + wide);
    float soft = max(0.07 + 0.22 * max(torn, s * s) + 0.5 * smoothstep(24.0, 4.0, t), 1.5 * t / (pc.lens.y * pc.target.z) / v_round.x);
    float a = smoothstep(0.0, soft, body) * v_state.y * near;
    if (a < 0.004) discard;
    vec3 eye = -normalize(v), normal = normalize(side * clamp(y / max(wide, 0.05), -1.0, 1.0) + eye * 0.7);
    float light = max(dot(normal, pc.sun.xyz), 0.0) * (0.4 + 0.9 * rags);
    float shine = pow(max(dot(normal, normalize(pc.sun.xyz + eye)), 0.0), 24.0) * smoothstep(0.45, 0.65, torn_);
    vec3 col = made() != 0u ? thrown_up(clamp(0.15 + 1.1 * light + 0.5 * (rags - 0.5), 0.0, 1.0), v_state.z, made() == 1u ? v_state.z : 9.0)
             : (vec3(0.016, 0.013, 0.012) + vec3(0.11, 0.095, 0.085) * light + vec3(0.22, 0.21, 0.20) * shine) * pc.sun.w;
    if (made() == 0u) col += vec3(0.95, 0.30, 0.05) * exp(-v_state.z / 0.10) * (1.0 - smoothstep(0.0, 0.45, s)) * rags;     // still in the light of the fire
    col = through_haze(col, -eye, t * length(v), t);
    return vec4(col * a, a);
}

// A flame that streams away from a tear, from a to b.
vec4 flame(vec3 v, float behind) {
    float s, t, all = pass(v, s, t);
    if (t > behind || all != s) discard;
    vec3 u = v_b - v_a, o = v * t - (v_a + u * s), side = normalize(cross(u, v) + 1e-6);
    // who looks along one that is close by would see rings around where it points
    float askew = mix(1.0, smoothstep(0.08, 0.30, length(cross(u, v)) / (length(u) * length(v))), smoothstep(0.03, 0.12, v_round.x / t));
    if (askew <= 0.0) discard;
    float own = float(v_what.x & 1023u), y = dot(o, side) / v_round.x, along = s * length(u) / v_round.x, wind = along - v_state.z * 19.0;
    y += (sea_noise(vec2(wind * 0.45, own)).x - 0.5) * 1.3 * s;
    // it is made of the same cells as the ball of fire, drawn out by the wind and flying off with it
    vec3 at = vec3(y * 0.30 + own * 0.37, wind * 0.13, own * 0.19 + v_state.z * 0.8);
    float big = textureLod(noise, at, 0.0).r;
    vec3 bend = vec3(big - 0.54, 0.54 - big, 0.5 * big - 0.27), cells = textureLod(noise, at * 1.9 + 0.31 + 0.5 * bend, 0.0).gba;
    vec3 finer = textureLod(noise, at * 5.3 + 0.77 + 0.8 * bend + 0.22 * cells, 0.0).gba;
    float fold = 0.34 * big + 0.42 * dot(cells, vec3(0.6, 0.3, 0.1)) + 0.24 * dot(finer, vec3(0.5, 0.3, 0.2));      // around 0.5
    float wide = mix(0.50, 0.95, smoothstep(0.0, 0.35, s)) * pow(max(1.0 - s, 0.0), 0.45), root = max(1.0 - along / (0.5 + 0.9 * big), 0.0);
    bool shot = v_state.x > 1.0;        // out of an explosion: broader, and there is no soot in it yet
    if (shot) wide = mix(0.75, 0.95, s) * pow(max(1.0 - s, 0.0), 0.7);
    float shreds = shot ? 0.6 + 1.0 * s : 0.45 + 2.6 * smoothstep(0.0, 1.0, s);     // towards its tip the wind tears it apart
    float body = wide - abs(y) - shreds * (0.60 - fold) - 0.75 * root * root;
    float a = smoothstep(0.0, 0.10 + 1.5 * t / (pc.lens.y * pc.target.z) / v_round.x, body) * smoothstep(0.0, 0.35, along) * v_state.y * v_round.y * askew;
    if (a < 0.004) discard;
    float soot = smoothstep(0.36, 0.60, 1.0 - 0.62 * dot(cells, vec3(0.6, 0.3, 0.1)) - 0.38 * dot(finer, vec3(0.5, 0.3, 0.2)));
    float hot = clamp((1.20 - 0.85 * s) * mix(0.42, 1.0, smoothstep(0.0, 0.55, body)) * (0.6 + 0.4 * v_state.x) - (0.18 + 0.62 * s) * soot, 0.0, 1.0);
    if (shot) hot = clamp(0.80 - 0.65 * s + 5.5 * (fold - 0.5) - 0.45 * abs(y) / max(wide, 0.05), 0.14, 1.0);
    vec3 col = through_haze(mix(vec3(0.03, 0.026, 0.024) * pc.sun.w, fire(hot), smoothstep(0.0, 0.10, hot)), normalize(v), t * length(v), t);
    a *= mix(0.6, 1.0, smoothstep(0.02, 0.25, hot));
    return vec4(col * a, a * 0.95);
}

// A spark, drawn out by how fast it flies, as film sees it: its light is added to what is behind it, and where there is a
// lot of it even green and blue are at their limit: yellow or white in the middle, then orange, and red at the edge.
vec3 spark(vec3 v, float behind) {
    float s, t, all = pass(v, s, t), hot = v_state.x, blur = v_state.z, own = fract(float(v_what.x) * 0.618);
    if (t > behind) discard;
    vec3 u = v_b - v_a, o = v * t - v_a - u * s;
    float r = mix(v_round.x, v_round.y, s), wide = max(r, 1.1 * t / (pc.lens.y * pc.target.z)), d = dot(o, o) / (wide * wide);
    float most = 0.5 * length(cross(u, v)) / (length(v) * wide), along = 2.0 * abs(all - 0.5) * most;       // half of its length, in widths
    float end = max(along - most, 0.0), y = along / (most + 1.0);
    float q = 1.0 - mix(max(d - end * end, 0.0) + y * y * y, d, blur);      // its ends are thinner and fainter; out of focus it is a disc
    if (q <= 0.0) discard;
    float light = 0.75 * exp(2.0 * hot + mix(-0.5, 0.7, own)) * v_state.y * r / wide * pow(q, mix(3.0, 0.35, blur))
                * mix(1.0, (0.8 + 0.4 * d) * inversesqrt(1.0 + most), blur);
    return 1.0 - exp(-light * before.a * clear_after(t * length(v)) * vec3(1.0, mix(0.18, mix(0.24, 0.32, blur), hot), mix(0.018, 0.035, hot)));
}

vec4 line(vec3 v, float behind) {
    float s, t, vv = dot(v, v);
    pass(v, s, t);
    if (t > behind) discard;
    vec3 o = v * t - (v_a + (v_b - v_a) * s);
    bool spray = v_what.y == 1u && made() == 1u, strand = v_what.y == 5u;
    float d = length(o), r = mix(v_round.x, v_round.y, strand ? s * s * (3.0 - 2.0 * s) : s);
    if (v_what.y == 1u && !spray) {                 // a drop: an egg from a to b with its thick end at a, and no two are alike
        vec3 mid = 0.5 * (v_a + v_b), k = v_a - v_b;
        t = max(dot(v, mid) / vv, 0.05);
        o = v * t - mid;
        k -= v * (dot(k, v) / vv);
        float len = max(length(k), 1e-5), along = dot(o, k / len) / (0.5 * len + r);
        o += k / len * (along * r - dot(o, k / len));
        d = length(o) / (1.0 - 0.28 * smoothstep(0.6, -0.9, along));
        r *= 0.70 + 0.30 * sea_noise(o.xy / max(length(o), 1e-5) * 0.7 + float(v_what.x & 1023u) * 1.7).x;
    }
    float pixel = t / (pc.lens.y * pc.target.z), wide = max(r, 0.62 * pixel);
    float soft = pixel + (spray ? 1.6 * r : 0.9 * r * (1.0 - smoothstep(3.0, 16.0, t)));    // out of focus close by
    float cover = clamp((wide - d) / soft + 0.5, 0.0, 1.0) * min(r / wide, 1.0);
    if (cover <= 0.003) discard;
    vec3 eye = -v / sqrt(vv);
    float far = t * sqrt(vv);
    if (spray) {                                    // a shred of water, torn into drops
        vec3 u = v_b - v_a;
        float len = length(u), own = float(v_what.x & 1023u), light = 0.7, across = dot(o, normalize(cross(u, v) + 1e-6)) / r, near = smoothstep(1.5, 3.5, r / pixel);
        float a = cover * smoothstep(0.25, 0.75, sea_noise(vec2(len * s / r * 1.3, across * 1.7) + own).x) * 0.8;
        if (near > 0.0) {                           // close by it is seen how: finer and finer, and drawn out along its way
            vec2 p = vec2(0.5 * dot(v * t - v_a, u) / (max(len, 1e-4) * r), across) + own * vec2(1.7, 2.3);
            float much = 1.25 * (1.0 - d / r) - 0.75, part = 1.25, cell = 0.7;
            for (int k = 0; k < 5; k++) {
                much += part * smoothstep(1.0, 3.0, r * cell / pixel) * (sea_noise(p / cell + 5.1 * float(k)).x - 0.5);
                p = vec2(0.96 * p.x - 0.28 * p.y, 0.96 * p.y + 0.28 * p.x);
                part *= 0.84;
                cell *= 0.5;
            }
            a = mix(a, 0.9 * smoothstep(0.0, 1.1, much) + 0.12 * smoothstep(-0.7, 0.5, much), near);
            light = mix(light, 0.35 + 0.55 * smoothstep(0.1, 1.3, much), near);
        }
        a *= smoothstep(2.0, 14.0, t);
        if (a < 0.004) discard;
        return vec4(through_haze(thrown_up(light, 0.0, 9.0), -eye, far, t) * a, a);
    }
    float x = clamp(d / wide, 0.0, 1.0);
    vec3 normal = o / max(wide, 1e-4) + eye * sqrt(max(1.0 - x * x, 0.0)), u = v_b - v_a;
    if (strand) normal += u * (6.0 * s * (1.0 - s) * (v_round.x - v_round.y) / max(dot(u, u), 1e-6));     // it is not even, and shines at a few places
    normal = normalize(normal);
    float see = max(dot(normal, eye), 0.0), mirror = 0.02 + 0.06 * pow(1.0 - see, 3.0);
    vec3 around = (sea.reach.w > 0.0 ? haze_along(normalize(v)) : sea.fog.rgb) * (0.55 + 0.45 * dot(normal, sea.rise.xyz));
    vec3 col = vec3(0.020, 0.015, 0.012) + around * mirror + vec3(0.9, 0.85, 0.78) * pc.sun.w * pow(max(dot(normal, normalize(pc.sun.xyz + eye)), 0.0), 50.0) * 0.28;
    col = through_haze(col, normalize(v), far, t);
    float a = cover * smoothstep(1.0, 9.0, t);      // right before the lens it would be a black pipe
    return vec4(col * a, a);
}

// The air around an explosion shines for a moment.
vec4 shine(vec3 v, float behind) {
    float t = max(dot(v, v_a) / dot(v, v), 0.05), d = length(v * t - v_a) / v_round.x, x = max(1.0 - d, 0.0);
    vec3 col = mix(vec3(1.0, 0.42, 0.14), vec3(1.0, 0.80, 0.52), x * x) * x * x * v_state.x * 0.75;
    return vec4(col * smoothstep(-0.6, 0.6, (behind - t) / v_round.x) * clear_after(t * length(v)), 0.0);
}

void main() {
    vec3 v = vec3((gl_FragCoord.xy / pc.target.z - pc.lens.zw) / pc.lens.xy, 1.0);      // t * v is a place t ahead
    float behind = 1.0 / (4.92 * nearness(max(texelFetch(solid, ivec2(gl_FragCoord.xy), 0).r, 0.0))), falls = -dot(v, sea.rise.xyz);
    if (sea.eye.w > 0.0 && falls > 0.0) behind = min(behind, max(sea.eye.z, 0.0) / falls);     // far away the sea has no depth of its own
    vec2 xy = gl_FragCoord.xy / pc.target.z;
    before = clouds_before(way, clouds, 0.5 * xy * pc.target.xy, v_what.y == 0u || v_what.y == 6u ? v_a.z : 0.5 * (v_a.z + v_b.z), haze_there(xy));
    if (before.a < 0.004) discard;
    if (v_what.y == 2u) {
        out_color = vec4(spark(v, behind), 0.0);
        out_hides = out_color;
        return;
    }
    out_color = v_what.y == 0u ? smoke(v, behind) : v_what.y == 3u ? spike(v, behind) : v_what.y == 4u ? flame(v, behind)
              : v_what.y == 6u ? shine(v, behind) : line(v, behind);
    if (before.a < 1.0) out_color = vec4(min(out_color.rgb, 1.0) * before.a + before.rgb * out_color.a, out_color.a) * covers(before.a);
    out_hides = out_color.aaaa;
}
