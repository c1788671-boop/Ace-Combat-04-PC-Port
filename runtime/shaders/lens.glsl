// Water on the lens of a camera that flies along outside, for light.frag.  It lies on the picture and
// does not move with what is seen.  Lengths are pixels of a picture with 1432 lines, the size of the
// recordings of a modern flight game in which all of this was measured: small drops are there at once,
// stay for a third of a second to a second and fade in a sixth.  Each has one to three parts, and each
// part shows a wide view of the picture around it, up to 290 pixels away, with a dark crescent along its
// lower side, so they stand out at the edge of a cloud and hardly at all in front of an even sky.  A few
// are large, break the light into colours, and after a moment many of those are blown outwards.
const float LENS_LINES = 1432.0;
float lens_wide;            // width of the picture in those pixels

vec2 lens_uv(vec2 at) { return clamp(vec2(pc.left, 0.0) + at / vec2(lens_wide, LENS_LINES) * (pc.area.xy - vec2(pc.left, 0.0)),
                                     vec2(pc.left, 0.0) + 0.002, pc.area.xy - 0.002); }

// What the edge of a drop adds to the picture in it: a dark crescent along its lower side, towards the
// middle of the picture, and hardly more light above.  All else about it is its surroundings.
float lens_edge(vec2 q, vec2 at, float turn) {
    vec2 low = normalize(vec2(1.35 - 2.0 * at.x / lens_wide, 0.9));
    float d = dot(q, mat2(cos(turn), sin(turn), -sin(turn), cos(turn)) * low);
    return -0.17 * smoothstep(0.1, 0.9, d) + 0.03 * smoothstep(0.1, 0.9, -d);
}

// Drops that stay where they are.  `size`: smallest and largest radius, `share` of the cells have one.
// best: how far away the piece is that it shows, how bright or dark that side of it is, how solid it is.
void lens_resting(vec2 at, float cell, vec2 size, float share, int salt, float pixel, inout vec4 best) {
    vec2 c = floor(at / cell);
    vec3 own = glass_hash(ivec3(ivec2(c), salt));
    float often = pow(3.3, own.y), age = lives(often) + 7.0 * own.x, life = floor(age), done = age - life;
    vec3 h = glass_hash(ivec3(ivec2(c) + ivec2(int(life) * 57, 0), salt + 1)), g = glass_hash(ivec3(ivec2(c) + ivec2(int(life) * 57, 0), salt + 2));
    if (h.z > share * sea.g_area.w) return;
    float r = mix(size.x, size.y, pow(h.x, 2.6)), turn = 6.2831853 * h.y;
    vec2 p = at - (c + 0.5) * cell - (g.xy - 0.5) * (cell - 2.6 * r);
    if (dot(p, p) > 1.7 * r * r) return;
    p /= r;
    float way = atan(p.y, p.x) - turn;
    float d = length(p) * (1.0 + 0.17 * sin(2.0 * way + 5.0 * g.z) + 0.11 * sin(3.0 * way + 40.0 * h.z));
    if (d >= 1.0) return;
    float part = 0.0, e = d, there = 1.0;
    vec2 q = p, lies = vec2(0.0);
    if (g.z > (r < 0.55 * size.y ? 0.86 : 0.60)) {  // some have two or three round parts, no two alike
        float parts = 2.0 + step(0.5, h.x), near = 9.0;
        for (float i = 0.0; i < parts; i++) {
            vec3 k = fract(g.yzx * vec3(23.1, 37.7, 13.3) + i * vec3(0.41, 0.73, 0.29));
            float at_ = turn + (i + 0.9 * (k.x - 0.5)) / parts * 6.2831853, big = 0.24 + 0.36 * k.y;
            vec2 o = (p - (0.92 - big) * vec2(cos(at_), sin(at_))) / big;
            float l = length(o * vec2(1.0, 0.8 + 0.5 * k.z));
            if (l < near) { near = l; q = o; part = i; lies = p - big * o; }
        }
        e = near;
    }
    vec3 k = fract(g * vec3(17.1, 31.7, 53.3) + part * vec3(0.37, 0.61, 0.83));
    // a wide view of the picture around it, the right way up, and wider still towards the edge
    vec2 look = q * (60.0 + mix(90.0, 230.0, k.y) * dot(q, q)) + 80.0 * lies + 50.0 * (k.xz - 0.5);
    float soft = clamp(1.6 * pixel / r, 0.12, 0.9), shade = lens_edge(q, at, 1.2 * (k.x - 0.5));
    if (e >= 1.0) {
        look = p * 0.8 * r;
        shade = 0.7 * lens_edge(p, at, 0.0);
        there = 0.75 * smoothstep(0.55, 0.85, d);
    } else there = mix(0.75 * smoothstep(0.55, 0.85, d), 1.0, 1.0 - smoothstep(1.0 - soft, 1.0, e));
    best = vec4(look, shade, there * (1.0 - smoothstep(1.0 - soft, 1.0, d)) * smoothstep(1.0, 1.0 - 0.17 * often, done) * min(r / (1.2 * pixel), 1.0));
}

// What a place in a large one shows, and how much brighter: it is a jumble of small pieces, each of which
// squeezes another part of the picture into itself, with a dark sickle on one side.
vec3 lens_piece(vec2 p, float r, vec2 seed, float turn) {
    vec2 q = p * (1.0 + 0.018 * r) + 30.0 * seed;
    q += 0.30 * sin(q.yx * 2.7 + 9.0 * seed);
    vec2 cell = floor(q), id = cell;
    float near = 9.0;
    for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
        vec2 o = cell + vec2(x, y), k = o + glass_hash(ivec3(ivec2(o), 491)).xy - q;
        float e = max(abs(k.x + 0.4 * k.y), abs(k.y - 0.4 * k.x));     // straight sides
        if (e < near) { near = e; id = o; }
    }
    vec3 k = glass_hash(ivec3(ivec2(id), 492));
    float far = length(p), way = 6.2831853 * k.z;
    if (far > 0.70 && dot(p, vec2(cos(turn), sin(turn))) > 0.45 * far) return vec3(p * 190.0, -0.02);
    return vec3(p * (40.0 + 130.0 * far * far) + (k.xy - 0.5) * vec2(170.0, 140.0) + mat2(cos(way), sin(way), -sin(way), cos(way)) * (q - id - 0.5) * (30.0 + 1.6 * r), 0.025 * (fract(k.z * 7.0) - 0.5));
}

// Large ones.  Each lives in a square of its own, `room` wide, and is blown up to `far`.  Returns what is
// seen in it, and how solid it is.
vec4 lens_large(vec2 at, float room, vec2 size, float far, float share, int salt, float pixel) {
    vec2 middle = 0.5 * vec2(lens_wide, LENS_LINES), c = floor(at / room);
    vec3 own = glass_hash(ivec3(ivec2(c), salt));
    float often = 0.85 * pow(1.8, own.y), age = lives(often) + 7.0 * own.x, life = floor(age), done = age - life;
    vec3 h = glass_hash(ivec3(ivec2(c) + ivec2(int(life) * 57, 0), salt + 1)), g = glass_hash(ivec3(ivec2(c) + ivec2(int(life) * 57, 0), salt + 2));
    if (h.z > share * sea.g_area.w) return vec4(0.0);
    float r = mix(size.x, size.y, pow(h.x, 1.8)), secs = done / often, blown = g.z < 0.55 ? max(secs - 0.36, 0.0) : 0.0;
    vec2 out_ = normalize((c + 0.5) * room - middle + vec2(1.0, 0.0));
    float go = min(blown * (380.0 + 900.0 * blown), far);
    vec2 start = (c + 0.5) * room - 0.5 * far * out_ + (g.xy - 0.5) * (room - far - 2.4 * r) * 0.8;
    vec2 p = at - start - go * out_;
    if (dot(p, p) > 5.0 * r * r) return vec4(0.0);
    float ends = blown > 0.0 ? 1.0 - smoothstep(0.24, 0.34, blown) : g.z < 0.55 ? 1.0 : 1.0 - smoothstep(0.40, 0.75, secs);
    if (ends <= 0.0) return vec4(0.0);
    p = vec2(dot(p, out_), dot(p, vec2(-out_.y, out_.x))) / r;
    float torn_ = smoothstep(0.0, 0.2, blown);
    p.x /= 1.0 + 0.7 * torn_;
    p.y /= mix(0.75 + 0.35 * h.y, 0.70, torn_);
    vec3 n = sea_noise(p * 2.3 + 50.0 * g.xy + 6.0 * blown);
    float d = length(p) * (0.87 + 0.27 * n.x);
    if (d >= 1.0) return vec4(0.0);
    float turn = 6.2831853 * fract(h.y * 7.0);
    vec2 seed = g.yx + 0.15 * floor(blown * 14.0);
    vec3 red = lens_piece(p * 0.93 - 0.03, r, seed, turn), green = lens_piece(p, r, seed, turn),
         blue = lens_piece(p * 1.07 + 0.03, r, seed, turn);
    vec3 col = vec3(textureLod(scene, lens_uv(at + red.xy), 0.0).r, textureLod(scene, lens_uv(at + green.xy), 0.0).g, textureLod(scene, lens_uv(at + blue.xy), 0.0).b);
    col *= 1.0 + 0.42 * lens_edge(p, at, 0.0) + green.z;
    return vec4(col, (1.0 - smoothstep(1.0 - clamp(2.4 * pixel / r, 0.10, 0.5), 1.0, d)) * ends);
}

// Where the sun shines at the wet lens there are patches of light, far out of focus: eight-sided like the
// opening of the camera, always at the same places and none in the middle of the picture, the brighter the
// nearer to the sun.  Some have the colours of a thin film.
vec3 lens_light(vec2 at, float strength, float pixel) {
    vec2 all = vec2(lens_wide, LENS_LINES);
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 2; i++) {
        float cell = 84.0 + 14.0 * float(i);
        vec2 from = floor(at / cell - 0.5);
        for (int k = 0; k < 4; k++) {
            vec2 c = from + vec2(k & 1, k >> 1);
            vec3 h = glass_hash(ivec3(ivec2(c), 421 + i)), g = glass_hash(ivec3(ivec2(c), 431 + i));
            vec2 middle = (c + h.xy) * cell, off = 2.0 * middle / all - 1.0;
            float r = cell * (0.31 + 0.14 * g.x), there = smoothstep(0.44, 0.74, length(off));
            if (h.z > there * (i == 0 ? 0.92 : 0.75)) continue;
            vec2 p = (at - middle) / r, a = abs(p + 0.04 * sin(3.0 * p.yx + 40.0 * g.xy));
            float d = max(max(a.x, a.y), 0.7071 * (a.x + a.y));
            if (d >= 1.0) continue;
            vec3 way = normalize(vec3((middle / all * sea.g_area.xy - sea.g_lens.zw) / sea.g_lens.xy, 1.0));
            float light = (i == 0 ? 0.05 + 0.75 * pow(g.y, 2.0) : 0.04 + 0.12 * g.y) * exp(-9.0 * (1.0 - dot(way, sea.g_sun.xyz)));
            vec3 col = vec3(1.0, 0.92, 0.87);
            if (i == 0 && g.z < 0.38) {
                float film = 3.4 * sea_noise(p * 2.4 + 50.0 * g.xy).x + 1.5 * dot(p, vec2(cos(40.0 * g.x), sin(40.0 * g.x)));
                col *= 0.72 + 0.28 * cos(6.2831853 * (film + vec3(0.0, 0.33, 0.67)));
            }
            sum += light * col * (1.0 - smoothstep(1.0 - clamp(2.0 * pixel / r, 0.08 + 0.2 * float(i), 0.6), 1.0, d));
        }
    }
    return sum * strength;
}

// How much of the picture the water hides there, in x, and what is seen in it, in yzw.
vec4 lens_water(vec2 uv) {
    vec2 size = vec2(textureSize(scene, 0)) * (pc.area.xy - vec2(pc.left, 0.0));
    lens_wide = LENS_LINES * pc.area.z * size.x / size.y;
    vec2 at = (uv - vec2(pc.left, 0.0)) / (pc.area.xy - vec2(pc.left, 0.0)) * vec2(lens_wide, LENS_LINES);
    float pixel = LENS_LINES / size.y;
    vec4 best = vec4(0.0), result = vec4(0.0);
    if (sea.g_sun.z > -0.2 && sea.g_sun.w > 0.0) result.yzw = lens_light(at, sea.g_area.w * sqrt(sea.g_sun.w), pixel);
    vec4 large = lens_large(at, 470.0, vec2(22.0, 48.0), 230.0, 0.20, 411, pixel);
    if (large.w == 0.0) large = lens_large(at + 90.0, 255.0, vec2(12.0, 26.0), 110.0, 0.36, 451, pixel);
    if (large.w > 0.0) {
        result.x = large.w;
        result.yzw += large.w * large.rgb;
        return result;
    }
    lens_resting(at, 36.0, vec2(2.9, 6.4), 0.80, 401, pixel, best);
    if (best.w == 0.0) lens_resting(at + 19.0, 66.0, vec2(4.4, 10.0), 0.60, 404, pixel, best);
    if (best.w == 0.0) lens_resting(at + 61.0, 190.0, vec2(9.0, 18.0), 0.42, 407, pixel, best);
    result.x = best.w;
    if (best.w > 0.0) {         // in front of the deep sky they are hardly seen
        vec3 there = textureLod(scene, lens_uv(at + best.xy), 0.0).rgb;
        result.yzw += best.w * there * (1.0 + best.z * mix(0.35, 1.0, smoothstep(0.35, 0.60, dot(there, LUMA))));
    }
    return result;
}
