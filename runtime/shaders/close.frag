#version 450
// What the ground is made of, as one sees it from close by: grass, soil with stones in it, rock, snow and paving.  Made once, each a square of
// WIDE metres that goes on into itself on all sides.  rg: its slope to the east and north, b: how bright, a: how high it is there.
layout(location = 0) out vec4 out_color;
layout(push_constant) uniform PC { float kind, side; } pc;      // side: how many dots a square has
const float WIDE = 4.0, TURN = 6.28319;

// Numbers of a place, 0 to 1; there are n of them side by side, then they begin again.
vec4 any_of(ivec2 c, int n, int of) {
    uvec2 q = uvec2(((c % n) + n) % n);
    uint a = (q.x * 1597334673u) ^ (q.y * 3812015801u) ^ (uint(of) * 2798796415u);
    a = (a ^ a >> 15u) * 2246822519u;
    a = (a ^ a >> 13u) * 3266489917u;
    a ^= a >> 16u;
    uint b = a * 1664525u + 1013904223u;
    b ^= b >> 14u;
    return vec4(uvec4(a >> 16u, a, b >> 16u, b) & 65535u) * (1.0 / 65536.0);
}

// Smooth lumps, n of them side by side.  x: -1 to 1, yz: slope for each metre.
vec3 lumps(vec2 p, int n, int of) {
    vec2 q = p * float(n) / WIDE, f = fract(q), u = f * f * f * (f * (f * 6.0 - 15.0) + 10.0), du = 30.0 * f * f * (f * (f - 2.0) + 1.0);
    ivec2 i = ivec2(floor(q));
    vec2 g[4];
    vec4 v;
    for (int k = 0; k < 4; k++) {       // each corner has a slope of its own: from numbers alone one would see the squares
        ivec2 o = ivec2(k & 1, k >> 1);
        float turn = TURN * any_of(i + o, n, of).x;
        g[k] = vec2(cos(turn), sin(turn));
        v[k] = dot(g[k], f - vec2(o));
    }
    float a = mix(v.x, v.y, u.x), b = mix(v.z, v.w, u.x);
    vec2 s = mix(mix(g[0], g[1], u.x), mix(g[2], g[3], u.x), u.y) + du * vec2(mix(v.y - v.x, v.w - v.z, u.y), b - a);
    return 1.5 * vec3(mix(a, b, u.y), s * float(n) / WIDE);
}

// What is seen from above so far: how high, its slope, how bright.
struct Top { float high; vec2 slope; float bright; };

// Stones, one in each of n places side by side, `many` of them there; small, large: how far they reach, in metres.  They have sides, and lie in the soil.
// differ: how unlike it they are; little of that is left of clods.
void stones(inout Top t, vec2 p, int n, float many, float small, float large, float differ, int of) {
    float each = WIDE / float(n);
    vec2 q = p / each;
    ivec2 i = ivec2(floor(q));
    for (int k = 0; k < 9; k++) {
        ivec2 c = i + ivec2(k % 3 - 1, k / 3 - 1);
        vec4 a = any_of(c, n, of), b = any_of(c, n, of + 1);
        if (a.z > many) continue;
        float r = mix(small, large, a.w * a.w * a.w), turn = TURN * b.x, lie = 0.55 + 0.40 * b.y;
        vec2 d = (q - vec2(c) - 0.2 - 0.6 * a.xy) * each, u = vec2(cos(turn), sin(turn));
        d = vec2(dot(d, u), dot(d, vec2(-u.y, u.x)) / lie) / r;
        if (dot(d, d) > 3.0) continue;
        // all of its sides together, the nearest most: on a cut stone it would be that one alone
        float far = 0.0, all = 0.0;
        vec2 side = vec2(0.0);
        for (int j = 0; j < 7; j++) {
            float w = TURN * (float(j) + 0.8 * fract(b.z * (3.7 + 5.3 * float(j)))) / 7.0;
            vec2 s = vec2(cos(w), sin(w)) * (0.90 + 0.45 * fract(b.w * (7.1 + 3.9 * float(j))));
            float e = exp2(20.0 * dot(d, s));
            all += e;
            side += e * s;
        }
        far = log2(all) / 20.0;
        side /= all;
        float tall = r * (0.26 + 0.26 * fract(17.0 * b.w)), h = 1.0 - far, dome = h > 0.0 ? h * (2.0 - h) : 0.0, top = 0.7 * t.high + tall * (1.35 * dome - 0.30);
        if (far < 1.0 && top > t.high) {
            vec2 s = -1.35 * tall / r * 2.0 * (1.0 - h) * side;
            s.y /= lie;
            t.high = top;
            t.slope = 0.7 * t.slope + vec2(s.x * u.x - s.y * u.y, s.x * u.y + s.y * u.x);
            t.bright = mix(t.bright, 0.70 + 0.55 * fract(5.0 * b.z), differ) * (0.80 + 0.20 * smoothstep(0.0, 0.35, h));
        } else t.bright *= 1.0 - 0.40 * exp(-7.0 * max(far - 1.0, 0.0)) * smoothstep(0.0, 0.01, tall);     // little light gets beside it
    }
}

Top soil(vec2 p) {
    Top t = Top(0.0, vec2(0.0), 1.0);
    float part = 0.026;
    for (int k = 0; k < 7; k++) {
        vec3 l = lumps(p, 6 << k, 20 + k);
        t.high += part * l.x;
        t.slope += part * l.yz;
        t.bright += (k < 3 ? 0.06 : 0.15) * l.x;
        part *= 0.50;
    }
    float some = clamp(0.5 + 0.9 * lumps(p, 5, 31).x, 0.0, 1.0);
    stones(t, p, 72, 0.85, 0.010, 0.034, 0.10, 36);     // clods
    stones(t, p, 27, 0.35 + 0.4 * some, 0.025, 0.080, 0.15, 38);
    stones(t, p, 120, 0.80 * some, 0.005, 0.014, 0.8, 40);
    stones(t, p, 48, 0.40 * some, 0.012, 0.036, 1.0, 42);
    stones(t, p, 16, 0.22, 0.025, 0.085, 1.0, 44);
    stones(t, p, 6, 0.10, 0.060, 0.150, 1.0, 46);
    return t;
}

// Blades of grass, in bunches that lean each its own way.
Top grass(vec2 p) {
    Top t = Top(0.0, vec2(0.0), 0.50);
    vec3 l = lumps(p, 32, 60);
    t.high = 0.01 * l.x;
    t.slope = 0.01 * l.yz;
    t.bright += 0.12 * l.x;
    const int N = 128, B = 18;      // places with blades, and with bunches
    const int REACH = 7;
    vec2 q = p * float(N) / WIDE;
    ivec2 i = ivec2(floor(q));
    for (int y = -REACH; y <= REACH; y++) for (int x = -REACH; x <= REACH; x++) {
        ivec2 c = i + ivec2(x, y);
        for (int k = 0; k < 3; k++) {
            vec4 a = any_of(c, N, 64 + 2 * k);
            vec2 root = (vec2(c) + a.xy) * WIDE / float(N), d = p - root;
            float most = 1.38 * (0.06 + 0.13 * a.w);        // longer it cannot be, nor stand up higher than 1.1 of that
            if (dot(d, d) > min(most * most, 0.0484) || 1.1 * most <= t.high) continue;
            vec4 b = any_of(c, N, 65 + 2 * k);
            // the bunch it belongs to
            vec2 w = root * float(B) / WIDE, out_of = vec2(0.0);
            ivec2 j = ivec2(floor(w - 0.5));
            float near = 9.0;
            vec4 of = vec4(0.5);
            for (int m = 0; m < 4; m++) {
                ivec2 e = j + ivec2(m & 1, m >> 1);
                vec4 f = any_of(e, B, 90);
                vec2 g = w - vec2(e) - f.xy;
                float far = dot(g, g);
                if (far < near) { near = far; of = f; out_of = g; }
            }
            float turn = TURN * (of.z + 0.55 * (a.z - 0.5)), len = (0.06 + 0.13 * a.w) * (0.45 + 0.75 * of.w) * (1.15 - 0.5 * min(near, 1.0));
            vec2 way = normalize(vec2(cos(turn), sin(turn)) + 1.6 * out_of);
            float along = dot(d, way) / len;
            if (along < 0.0 || along > 1.0) continue;
            float bend = (b.x - 0.5) * 0.9 * along * along * len, off = dot(d, vec2(-way.y, way.x)) - bend, wide = (0.0032 + 0.0030 * b.y) * (1.0 - 0.75 * along * along);
            if (abs(off) > wide) continue;
            float high = len * (0.30 + 0.75 * of.w) * along * (1.9 - 1.05 * along) * (0.8 + 0.4 * b.z);
            if (high <= t.high) continue;
            t.high = high;
            t.slope = 1.1 * off / wide * vec2(way.y, -way.x) - 0.35 * way * (along - 0.4);
            t.bright = (0.60 + 0.80 * along) * (0.72 + 0.56 * b.w) * (0.85 + 0.30 * fract(9.0 * of.z));
        }
    }
    return t;
}

// Rock that has broken along planes: of n x n pieces side by side the highest counts, each a plane that leans its own way.
void broken(inout Top t, vec2 p, int n, float tall, float lean, int of) {
    float each = WIDE / float(n), first = -9.0, second = -9.0;
    vec2 q = p / each, slope = vec2(0.0);
    ivec2 i = ivec2(floor(q));
    vec4 its = vec4(0.5);
    for (int k = 0; k < 25; k++) {
        ivec2 c = i + ivec2(k % 5 - 2, k / 5 - 2);
        vec4 a = any_of(c, n, of), b = any_of(c, n, of + 1);
        vec2 d = q - vec2(c) - a.xy, s = lean * 2.0 * (b.xy - 0.5);
        float turn = TURN * a.z;
        vec2 u = vec2(cos(turn), sin(turn)), e = vec2(dot(d, u), dot(d, vec2(-u.y, u.x))) * vec2(0.75, 1.35);      // longer than wide
        float far = dot(e, e), h = 0.9 * a.w + dot(d, s) - 0.85 * far;
        if (h > first) {
            second = first;
            first = h;
            its = b;
            e = -1.7 * e * vec2(0.75, 1.35);
            slope = s + 0.35 * vec2(e.x * u.x - e.y * u.y, e.x * u.y + e.y * u.x);
        } else second = max(second, h);
    }
    float open = smoothstep(0.0, 0.10, first - second);
    t.high += tall * (first - 0.6);
    t.slope += tall / each * slope;
    t.bright *= (0.84 + 0.32 * its.w) * (0.72 + 0.28 * open);
}

Top rock(vec2 p) {
    Top t = Top(0.0, vec2(0.0), 1.06);
    vec3 w = lumps(p, 9, 110), v = lumps(p, 9, 111), a = lumps(p, 31, 112), b = lumps(p, 31, 113);
    vec2 q = p + 0.10 * vec2(w.x, v.x) + 0.025 * vec2(a.x, b.x);
    broken(t, q, 5, 0.17, 0.75, 100);
    broken(t, q, 13, 0.065, 0.80, 102);
    broken(t, q, 37, 0.022, 0.80, 104);
    float part = 0.0045;
    for (int k = 0; k < 4; k++) {
        vec3 l = lumps(p, 48 << k, 114 + k);
        t.high += part * l.x;
        t.slope += part * l.yz;
        t.bright += 0.09 * l.x;
        part *= 0.48;
    }
    return t;
}

Top snow(vec2 p) {
    Top t = Top(0.0, vec2(0.0), 1.0);
    vec3 a = lumps(p, 4, 126), b = lumps(p, 4, 127), c = lumps(p, 11, 128), d = lumps(p, 11, 129);
    vec2 r = p + 0.16 * vec2(a.x, b.x) + 0.03 * vec2(c.x, d.x);
    float part = 0.026;
    for (int k = 0; k < 4; k++) {
        vec3 l = lumps(p, (3 << k) + k, 130 + k);
        t.high += part * l.x;
        t.slope += part * l.yz;
        part *= 0.40;
    }
    part = 0.011;
    for (int k = 0; k < 3; k++) {       // and where the wind has drawn it out: longer than wide, across the square so that it still goes on into itself
        vec3 l = lumps(vec2(r.x + r.y, 2.0 * (r.y - r.x)), (5 << k) + k, 135 + k);
        t.high += part * l.x;
        t.slope += part * vec2(l.y - 2.0 * l.z, l.y + 2.0 * l.z);
        part *= 0.42;
    }
    for (int k = 0; k < 2; k++) {       // grains
        vec3 l = lumps(p, 190 << k, 140 + k);
        t.high += 0.0012 * l.x;
        t.slope += 0.0008 * l.yz;
        t.bright += 0.05 * l.x;
    }
    return t;
}

Top paving(vec2 p) {
    Top t = Top(0.0, vec2(0.0), 1.0);
    vec3 a = lumps(p, 6, 150), b = lumps(p, 14, 151);
    t.bright += 0.06 * a.x + 0.05 * b.x;
    for (int k = 0; k < 3; k++) {
        vec3 l = lumps(p, 90 << k, 152 + k);
        t.slope += 0.0010 * l.yz;
        t.high += 0.0010 * l.x;
        t.bright += (k == 2 ? 0.09 : 0.05) * l.x;
    }
    // cracks: where pieces meet, but only few of them have come apart
    const int N = 4;
    vec2 q = (p + 0.05 * vec2(lumps(p, 13, 160).x, lumps(p, 13, 161).x) + 0.012 * vec2(lumps(p, 60, 162).x, lumps(p, 60, 163).x)) * float(N) / WIDE;
    ivec2 i = ivec2(floor(q)), mine = i;
    vec2 to = vec2(9.0);
    for (int k = 0; k < 9; k++) {
        ivec2 c = i + ivec2(k % 3 - 1, k / 3 - 1);
        vec2 d = vec2(c) + 0.1 + 0.8 * any_of(c, N, 164).xy - q;
        if (dot(d, d) < dot(to, to)) { to = d; mine = c; }
    }
    float open = 0.0, own = any_of(mine, N, 165).x;
    for (int k = 0; k < 25; k++) {
        ivec2 c = mine + ivec2(k % 5 - 2, k / 5 - 2);
        if (c == mine) continue;
        vec2 d = vec2(c) + 0.1 + 0.8 * any_of(c, N, 164).xy - q, across = d - to;
        float off = dot(0.5 * (to + d), across) / length(across) * WIDE / float(N), both = fract(own + any_of(c, N, 165).x);      // the same from either side
        if (both < 0.20) open = max(open, (1.0 - smoothstep(0.002, 0.006, off)) * (0.5 + 2.5 * both));
    }
    t.bright *= 1.0 - 0.45 * open;
    t.high -= 0.006 * open;
    return t;
}

void main() {
    vec2 p = gl_FragCoord.xy * WIDE / pc.side;
    Top t = pc.kind < 0.5 ? grass(p) : pc.kind < 1.5 ? soil(p) : pc.kind < 2.5 ? rock(p) : pc.kind < 3.5 ? snow(p) : paving(p);
    float on_the_whole = pc.kind < 0.5 ? 0.953 : pc.kind < 1.5 ? 0.923 : pc.kind < 2.5 ? 0.958 : 1.0;      // measured
    // slopes up to 2, twice as bright as on the whole, heights from 10 cm below to 20 above
    out_color = vec4(0.5 + 0.25 * t.slope, 0.5 * t.bright / on_the_whole, (t.high + 0.10) / 0.30);
}
