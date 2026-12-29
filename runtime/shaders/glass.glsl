// Water on the canopy, for light.frag.  The drops are placed by the direction they are seen
// in from the seat, in axes fixed to the aircraft: the wind meets the glass at one point
// below the nose and runs away from it on all sides, so up the windscreen and back overhead.
// Nothing is remembered from picture to picture but how wet the glass is, whether it is raining on
// it, and for how long the wind has pushed the water.
// What moves, how fast, and how a drop begins, looks and ends is measured in recordings of a modern
// flight game.  Where rain hits, a mark is there at once.  Most stay where they are, small ones for a
// moment, larger ones for as long as it rains: without them all of the glass seems to slide.  The others
// creep away from a point 22 degrees below the nose, are gone in half a second, and do not differ much
// from their neighbours in the way they go.  A few drops gather water instead: they begin as a point, grow
// as they creep, and after a second or two let go all at once.
vec3 glass_hash(ivec3 c) {
    uvec3 q = uvec3(c & 65535) * uvec3(1597334673u, 3812015801u, 2798796415u);
    uint n = (q.x ^ q.y ^ q.z) * 1597334673u;
    n ^= n >> 15;
    uvec3 m = uvec3(n, n * 2246822519u, n * 3266489917u);
    return vec3((m ^ (m >> 16)) & 65535u) / 65535.0;
}

// `at`: along the wind, and across it, in radians.  Each of these keeps in `best` the place
// inside the drop (-1 to 1, across its long side and along it), how solid it is there, and its size.
// The windscreen leans far back and curves away to the sides, so a drop on it is seen from low down:
// flat, and hanging to the outside.  Beside the seat (`beside` is 1 there) the glass is upright: round.
float beside;
float plump, kept;      // 1 for the drops of rain, which are rounder than the spray of a cloud; of the drop kept
float ahead_;           // 1 on the windscreen, 0 over and beside the seat: ahead, rain leaves more drops, small, flat and dark
vec2 sizes;             // the smallest and the largest radius of the drops of rain that creep
mat2 lean;              // from along and across the wind to across and along the drops
vec2 whim;              // of the drop kept: a number of its own, and how worn it is, from 0 to 1
vec2 beat, quick;       // the outlines waver, and all of it trembles in the wind
void keep(vec2 p, float r, float whole, float pixel, vec2 own, inout vec4 best) {
    if (r <= best.w) return;
    p = lean * p / r;
    if (dot(p, p) > 2.0) return;
    vec4 h = fract(own.x * vec4(3.1, 7.3, 13.7, 29.3));
    vec2 now = sin(quick + own.x * vec2(131.0, 217.0));
    p = (p + 0.00018 / r * now.yx) * (1.0 + 0.05 * now);
    whole *= 1.0 + (0.14 + 0.08 * smoothstep(0.0026, 0.0016, r)) * now.x;
    p.x += ((h.z - 0.5) * 0.36 + 0.045 * now.y) * p.y;                                  // each lies a little its own way,
    p.x /= mix(mix(0.19 + 0.30 * h.x, mix(0.40 + 0.40 * h.x, 0.27 + 0.20 * h.x, ahead_), plump) + 0.17 * smoothstep(0.0034, 0.0012, r), 0.75 + 0.30 * own.x, beside);   // small ones are rounder,
    p.x *= 1.0 + (h.w - 0.5) * 0.7 * p.y;                                               // most are thicker at one end,
    p.x -= (1.0 - 0.8 * beside) * (1.0 - 0.6 * plump * (1.0 - ahead_)) * (0.08 + 1.15 * h.y * sqrt(h.y)) * (p.y * p.y - 0.33);   // and the ends bend up
    float torn_ = fract(own.x * 53.7), rough = (0.5 + 0.5 * smoothstep(0.0014, 0.0028, r)) * (0.45 + 0.7 * torn_ * torn_ * torn_) * (1.0 - 0.6 * plump * (1.0 - 0.4 * ahead_));
    float d = mix(length(p), 1.08 * max(abs(p.x), abs(p.y)), 0.10 + (0.75 - 0.35 * plump) * h.x * h.w)
            * (1.0 + 0.15 * rough * sin(3.1 * p.y + 4.7 * p.x + 40.0 * own.x + 1.7 * sin(beat.x + 50.0 * own.x))
                   + 0.14 * rough * sin(8.7 * p.y - 2.3 * p.x + 91.0 * own.x + 2.2 * sin(beat.y + 70.0 * own.x)));
    if (d >= 1.0) return;
    if (plump > 0.0) p *= d / max(length(p), 1e-3);             // so that its length is 1 at the outline, which is sharp
    best = vec4(p, whole * (1.0 - smoothstep(1.0 - clamp(2.4 * pixel / r, plump > 0.0 ? 0.04 : 0.5 + 0.4 * own.y, 0.9), 1.0, d)), r);
    whim = own;
    kept = plump;
}

// Drops come and go one by one, never at once: seconds, counted in `sea.side.w`, times the lives
// a second, of which a whole number fits into the 512 where it starts again.
float lives(float rate) { return sea.side.w * floor(rate * 512.0 + 0.5) / 512.0; }

// The rain comes in gusts.  Each drop asks for the one it fell in, `ago` seconds back: so none that is
// there changes when the next one comes.
float gust(float ago) {
    float t = (sea.side.w - ago) * 6.2831853 / 512.0;
    return 1.0 + 0.36 * sin(456.0 * t + 1.3 * sin(155.0 * t)) + 0.28 * sin(196.0 * t + 1.0);
}

// Specks stay where they landed, for a time that differs from one to the next: `rate` holds the fewest
// lives a second, and how many times as many the shortest have.  `share` of the places are taken.
// Most are so thin that they are hardly seen, a few are as dark as the large ones.
void resting(vec2 at, float cell, float size, float dark, float share, vec2 rate, int salt, float pixel, inout vec4 best) {
    float row = floor(at.x / cell), fan = max(sin((row + 0.5) * cell), 0.03), n = max(floor(6.2831853 * fan / cell), 1.0);
    float col = floor(at.y / 6.2831853 * n);
    ivec3 c = ivec3(int(col), int(row), salt);
    vec3 own = glass_hash(c);
    float often = rate.x * pow(rate.y, own.y), age = lives(often) + own.x * 7.0, life = floor(age), done = age - life;
    vec3 h = glass_hash(c + ivec3(int(life) * 57, 0, 1)), g = glass_hash(c + ivec3(int(life) * 57, 0, 2));
    float here = share * (0.6 + 0.4 * gust(done / often)) - h.z;
    if (here <= 0.0) return;
    // the larger, the longer it stays
    float r = size * (1.12 - 0.24 * own.y) * (0.0012 + 0.0009 * pow(h.x, 1.6) + 0.0010 * pow(h.x, 13.0)) * smoothstep(0.0, 0.05, here);
    // one in three has fallen in two
    vec2 half_ = h.y < 0.33 && r < 0.0022 ? (0.0014 + 0.0018 * g.z) * vec2(cos(19.0 * h.y), sin(19.0 * h.y)) : vec2(0.0);
    vec2 p = vec2((at.x / cell - row - 0.5) * cell, (at.y / 6.2831853 * n - col - 0.5) * 6.2831853 / n * fan)
           - (g.xy - 0.5) * (vec2(cell, 6.2831853 / n * fan) - 2.0 * (r + abs(half_)));
    if (dot(p, half_) < 0.0) { half_ = -half_; r *= 0.8; }
    keep(p - half_, r, dark * exp(-2.4 * own.z) * (1.0 + 0.6 * exp(-own.z / 0.06)) * smoothstep(1.0, 0.7, done), pixel, vec2(g.z, 0.0), best);
}

// Rain below the clouds leaves far fewer drops than their spray, but up to six times as large, and each is there
// in full until the next takes its place.  On the windscreen nearly all of them creep, beside the seat half of
// them.  These are the others.  `size`: the smallest and the largest radius.
void landed(vec2 at, float cell, vec2 size, float share, vec2 rate, int salt, float pixel, inout vec4 best) {
    float row = floor(at.x / cell), fan = max(sin((row + 0.5) * cell), 0.03), n = max(floor(6.2831853 * fan / cell), 1.0);
    float col = floor(at.y / 6.2831853 * n);
    ivec3 c = ivec3(int(col), int(row), salt);
    vec3 own = glass_hash(c);
    float age = lives(rate.x * pow(rate.y, own.y)) + own.x * 7.0, life = floor(age), done = age - life;
    vec3 h = glass_hash(c + ivec3(int(life) * 57, 0, 1)), g = glass_hash(c + ivec3(int(life) * 57, 0, 2));
    if (h.z > share) return;
    float r = mix(size.x, size.y, h.x * h.x * sqrt(h.x));
    vec2 p = vec2((at.x / cell - row - 0.5) * cell, (at.y / 6.2831853 * n - col - 0.5) * 6.2831853 / n * fan)
           - (g.xy - 0.5) * (vec2(cell, 6.2831853 / n * fan) - 2.1 * r);
    keep(p, r, (0.60 + 0.40 * own.z) * smoothstep(1.0, 0.85, done), pixel, vec2(g.z, 0.0), best);
}

// The others creep along with the wind.  Where it meets the glass it stands still, and it is the faster
// the further from there, up to where the glass stops leaning back; from there on over the seat it keeps its pace.
// All that is at one place goes at one pace, so ways are measured in the seconds they take: `when` counts them
// from about there back to that point, never reached.
const float EVEN = 0.90, EVEN_PACE = 0.243 * pow(EVEN, 1.62), EVEN_WHEN = -6.64 * pow(EVEN, -0.62);
float pace(float far) { return 0.243 * pow(min(far, EVEN), 1.62); }
float when(float far) { return -6.64 * pow(min(far, EVEN), -0.62) + max(far - EVEN, 0.0) / EVEN_PACE; }
float where_(float seconds) { return pow(-min(seconds, EVEN_WHEN) / 6.64, -1.613) + max(seconds - EVEN_WHEN, 0.0) * EVEN_PACE; }
// Its ways are not quite straight: near the nose they rise, farther out they sink.  The direction from
// that point in which a drop at `at` set out.
float way(vec2 at) { return at.y + 0.030 * sin(at.y) * log(cosh(3.2 * (log(clamp(at.x, 0.2, 2.0)) + 0.766))); }

// Each has a room of its own, `room` seconds long and `wide` across, in which it lives again and again,
// each time at another place.  `gather`: it begins as a point and grows until it lets go.  Otherwise it
// lands, soaks away and gets ragged.  Drops of rain stay as they are.
void creeping(vec2 at, float fan, float room, float wide, float share, float grown, vec2 rate, bool gather, int salt, float pixel, inout vec4 best) {
    vec3 first = glass_hash(ivec3(salt, 7, 77));
    float far = max(at.x, 0.03), now = when(far);
    now += 0.03 * sin(2.9 * now + 5.0 * at.y);                  // the glass is not quite even
    float row = floor(now / room + first.x), middle = min(where_((row + 0.5 - first.x) * room), 3.0);
    float n = max(floor(6.2831853 * max(sin(middle), 0.1) / wide), 1.0);
    float y = (way(at) + 0.004 * sin(6.0 * log(far) + 5.0 * at.y)) / 6.2831853 * n + first.y, lane = floor(y);
    ivec3 c = ivec3(int(lane), int(row) + 2048, salt);
    vec3 own = glass_hash(c);
    float often = rate.x * pow(rate.y, own.y), age = lives(often) + own.x * 7.0, life = floor(age), done = age - life;
    vec3 h = glass_hash(c + ivec3(int(life) * 57, 0, 1)), g = glass_hash(c + ivec3(int(life) * 57, 0, 2));
    float here = share * pace(middle) * gust(done / often) - h.z;       // as many to every part of the glass,
    float over = mix(pow(max(middle / EVEN, 1.0), 1.62), 1.0, max(plump, sea.g_rain.w));
    if (over > 1.0) here = min(here + h.z, 1.0) / over - h.z;           // but of the spray fewer over the seat
    if (plump > 0.0 && sizes.x < 0.002) here = share * pace(middle) * (1.0 - smoothstep(0.60, 1.00, middle)) - h.z;     // but these ahead
    if (here <= 0.0) return;
    float full = (gather ? mix(0.0026, 0.0065, h.x * sqrt(h.x)) : mix(0.0023, 0.0055, h.x * sqrt(h.x)) + 0.0014 * pow(h.x, 14.0)) * (1.0 + 0.3 * beside);
    if (plump > 0.0) full = mix(sizes.x, sizes.y, h.x * h.x * mix(sqrt(h.x), h.x, ahead_));
    float lasts = 1.0 / often, across = 6.2831853 / n * fan;
    float r = full * (gather ? sqrt(grown * mix(0.04, 1.0, done * (1.2 - 0.2 * done))) : 1.0) * smoothstep(0.0, 0.05, here);
    float gone = (row + 0.5 - first.x) * room + (done - 0.5) * lasts * (0.92 + 0.16 * g.z) + (fract(h.y * 9.7) - 0.5) * max(room - lasts, 0.0);
    float aside = (g.x - 0.5) * max(across - 2.2 * full, 0.0) + 0.07 * (g.y - 0.5) * (done - 0.5) * lasts * pace(far);
    float soaks = fract(h.y * 17.3) < 0.7 ? 0.70 : 0.06;         // most soak away, the others are gone at once
    float whole = (0.34 + 0.66 * own.z * sqrt(own.z)) * (gather ? smoothstep(1.0, 0.97, done) : clamp((1.03 - done) / soaks, 0.0, 1.0));
    if (plump > 0.0) whole = (0.60 + 0.40 * own.z) * smoothstep(1.0, 0.90, done);
    keep(vec2((now - gone) * pace(far), (y - lane - 0.5) * across - aside), r, whole, pixel, vec2(h.y, gather ? 0.0 : smoothstep(0.25, 1.0, done)), best);
}

// Beside and behind the seat some are torn off: a thread first, then a long drop that is gone in a
// moment, with a thin wet trail.  Those of rain are slower, and their trail is as wide as they are, a band with
// dark edges.  Returns how solid the trail is.
float torn(vec2 at, float fan, float share, float pixel, inout vec4 best) {
    const float LANES = 60.0, GAP = 1.2;
    float y = at.y * LANES / 6.2831853, lane = floor(y);
    vec3 own = glass_hash(ivec3(int(lane), 4, plump > 0.0 ? 187 : 177));
    float s = at.x / GAP + own.x * 61.0 - lives((plump > 0.0 ? 1.0 + 0.3 * own.y : 1.6 + 0.4 * own.y) / GAP), row = floor(s);
    vec3 h = glass_hash(ivec3(int(lane), int(row), plump > 0.0 ? 188 : 178));
    if (h.z > share) return 0.0;
    float wide = 6.2831853 / LANES * fan, along = (s - row - 0.7) * GAP, across = (y - lane - 0.5) * wide - (h.y - 0.5) * wide * 0.7;
    float grown = (at.x - along - 1.05 - 0.6 * h.x) / 0.45;                 // where it is, from where it was torn off
    if (grown <= 0.0) return 0.0;
    grown = min(grown, 1.0);
    across += 0.004 * sin(6.0 * (at.x + 9.0 * h.x)) * grown;
    float half_ = mix(0.0008, plump > 0.0 ? 0.0038 + 0.0014 * h.y : 0.0060 + 0.0025 * h.y, grown * grown), thin = max(half_, 0.7 * pixel);
    vec2 p = vec2(along / mix(0.030, plump > 0.0 ? 0.011 : 0.018, grown), across / thin);
    float d = length(p);
    if (d < 1.0 && thin > best.w) {
        best = vec4(lean * p, (1.0 - smoothstep(1.0 - min(2.4 * pixel / thin, 0.8), 1.0, d)) * min(half_ / thin, 1.0), thin);
        whim = vec2(h.y, 0.0);
        kept = plump;
    }
    float trail = 1.0 + along / (0.16 * grown + 1e-4), line = max(0.0010, 0.6 * pixel), off = abs(across) / max(0.9 * half_, pixel);
    return along < 0.0 && trail > 0.0 ? 0.5 * mix(trail * trail * (1.0 - smoothstep(0.3 * line, line, abs(across))),
        trail * (0.7 + 1.1 * smoothstep(0.5, 0.95, off)) * smoothstep(1.2, 1.0, off), plump) : 0.0;
}

// Now and then one lets go near the nose and shoots across the glass, along the same ways but more than
// three times as fast, so faster and faster, and is gone in half a second.  Some have a slim dark head that
// wavers, may swell to a ring, and draws a line that runs out in a faint wet trail; the others are a
// pale band.  They are counted along the flow and travel with it, so none begins where another did.
// Returns how dark and how pale.
vec2 shooting(vec2 at, float fan, float share, float pixel) {
    const float ROOM = 4.0, LANES = 84.0;
    float far = clamp(at.x, 0.05, 2.0), y = way(at) / 6.2831853 * LANES, lane = floor(y);
    vec3 own = glass_hash(ivec3(int(lane), 3, 277));
    float faster = 3.6 + 0.5 * own.x, s = when(far) / ROOM - lives(faster / ROOM) + 8.0 * own.y, row = floor(s);
    ivec3 c = ivec3(int(lane), int(row) & 65535, 278);
    vec3 h = glass_hash(c), g = glass_hash(c + ivec3(0, 0, 1));
    if (h.z > share) return vec2(0.0);
    float head = (row + 0.70 + 0.25 * h.x - s) * ROOM, lasts = 0.25 + 0.52 * g.y;       // it is that far ahead, in seconds of the slow
    float done = (when(far) + head - when(mix(0.33, 0.50, g.x))) / (faster * lasts);
    if (done <= 0.0 || done >= 1.0) return vec2(0.0);
    float along = -head * pace(far), across = (y - lane - 0.5 - 0.6 * (g.z - 0.5)) * 6.2831853 / LANES * fan;
    across += 0.0011 * (sin(31.0 * at.x + 40.0 * h.x) + sin(14.0 * at.x + 90.0 * h.y));         // it does not go quite straight
    float whole = smoothstep(0.0, 0.12, done) * smoothstep(1.0, 0.62, done), long_ = smoothstep(0.0, 0.30, done);
    if (h.y > 0.5) {
        long_ *= 0.016 + 0.034 * h.x;
        float in_ = 1.0 + along / long_;                        // 1 at its front, 0 at its end
        return vec2(0.0, in_ > 0.0 ? whole * smoothstep(0.0, 0.12, in_) * smoothstep(1.05, 0.97, in_) * (1.0 - smoothstep(0.35, 1.0, abs(across) / max(0.0024, pixel))) : 0.0);
    }
    long_ *= 0.020 + 0.022 * h.x;
    float swells = fract(h.y * 6.1) < 0.45 ? smoothstep(0.35, 0.80, done) : 0.0, flicker = lives(4.3) * 6.2831853 + 50.0 * h.x;
    float now = 0.74 + 0.26 * sin(flicker) * sin(1.0 + 1.418604 * flicker);
    float ahead = along / 0.0042 + 0.6, e = length(vec2(ahead / (1.0 + 0.5 * swells), across / max(mix(0.0013, 0.0027, swells), 0.8 * pixel)));
    float dark = (1.0 - smoothstep(0.45, 1.0, e)) * mix(1.0, smoothstep(0.15, 0.75, e), 0.85 * swells);
    if (along < 0.0) {
        float in_ = 1.0 + along / long_, thin = max(0.0008 + 0.0010 * (1.0 - in_), 0.8 * pixel);
        if (in_ > 0.0) dark = max(dark, (0.12 + 0.45 * in_ * in_) * (1.0 - smoothstep(0.3, 1.0, abs(across) / thin)));
        dark = max(dark, 0.16 * max(1.0 + along / (2.2 * long_ + 1e-4), 0.0) * (1.0 - smoothstep(0.3, 1.0, abs(across) / 0.0028)));
    }
    return vec2(whole * now * dark, 0.0);
}

// Drops near the sun are lit through and through, and far out of focus: soft discs of light.
vec3 discs(vec2 at, float share) {
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 2; i++) {
        float cell = 0.075 + 0.05 * float(i), row = floor(at.x / cell), fan = max(sin((row + 0.5) * cell), 0.05);
        float n = max(floor(6.2831853 * fan / cell), 1.0), col = floor(at.y / 6.2831853 * n);
        vec3 h = glass_hash(ivec3(int(col), int(row), 300 + i)), g = glass_hash(ivec3(int(col), int(row), 310 + i));
        if (h.z > share) continue;
        float r = cell * (0.20 + 0.12 * h.x);
        vec2 p = vec2((at.x / cell - row - 0.5) * cell, (at.y / 6.2831853 * n - col - 0.5) * 6.2831853 / n * fan) - (g.xy - 0.5) * (cell - 2.0 * r);
        float d = length(p) / r;
        sum += (1.0 - smoothstep(0.82, 1.0, d)) * (0.75 + 0.25 * d * d) * (0.4 + 0.6 * h.y) * mix(vec3(1.0, 0.72, 0.52), vec3(1.0, 0.93, 0.78), g.z);
    }
    return sum;
}

// Below the clouds a drop of rain is a small lens: it shows a wide view of all that is around it, the right way up,
// with a dark crescent on its lower side, where the cockpit is.  So before an even sky there is hardly more than
// that, and before the sea it is pale; some catch the light of the sky.  The smallest are dark dots.  Ahead, where
// the glass leans far back, most are dark all over.  `size`: its radius in pixels.
vec3 clear_drop(vec3 v, vec3 thin, vec3 broad, vec2 p, float size, vec3 bright) {
    vec3 out_ = thin * p.x + broad * p.y, low = -sea.g_up.xyz - 1.5 * sea.over.xyz, c;
    vec4 h = fract(whim.x * vec4(41.3, 23.7, 77.1, 11.9));
    float d = length(p), tiny = smoothstep(5.0, 2.5, size), turn = 1.4 * (h.y - 0.5), all_ = ahead_ * step(h.w, 0.80), some = ahead_ - all_;
    for (int k = 0; k < 3; k++) {
        vec3 look = v + out_ * (0.04 + 0.12 * d * d) * (1.0 - 0.7 * ahead_) * (0.93 + 0.07 * float(k));
        c[k] = textureLod(scene, clamp((look.xy / look.z * sea.g_lens.xy + sea.g_lens.zw) / sea.g_area.xy * pc.area.xy, vec2(pc.left, 0.0) + 0.002, pc.area.xy - 0.002), 0.0)[k];
    }
    vec2 down = normalize(vec2(dot(low, thin), dot(low, broad)) + 1e-4);
    float under = dot(p, mat2(cos(turn), sin(turn), -sin(turn), cos(turn)) * down) / max(d, 1e-3);
    c += max(bright - c, 0.0) * (0.10 + 0.55 * h.x * h.x * h.x) * smoothstep(0.5, -0.5, under);
    return c * (1.0 - (0.70 + 0.28 * h.z - 0.02 * ahead_) * smoothstep(-0.35 - 1.25 * all_ + 0.40 * some, 0.55 - 0.75 * all_ + 0.25 * some, under)
                      * mix(smoothstep(0.15 + 0.35 * h.w, 0.95, d), 1.0, all_)) * (1.0 - 0.60 * tiny * (1.0 - all_));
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
    beside = smoothstep(0.75, 1.4, at.x);
    float pixel = 1.0 / (sea.g_lens.y * sea.view.z), to_sun = acos(clamp(dot(v, sea.g_sun.xyz), -1.0, 1.0));
    vec4 result = vec4(0.0);
    float glow = wet * sea.g_sun.w;
    if (glow > 0.0 && to_sun < 1.1)
        result.yzw = glow * (0.17 * exp(-to_sun * to_sun / 0.16) * discs(at, 0.45) + 0.07 * exp(-to_sun * to_sun / 0.10) * vec3(1.0, 0.92, 0.80));

    // the directions along and across the wind there
    vec3 across = (sea.side.xyz * over - sea.over.xyz * side) / fan, along = cross(across, v);
    if (dot(along, sea.wind.xyz) > 0.0) along = -along;
    // and those the drops lie in: the glass is met at the same angle on flat ovals around a point below
    // the nose, twice as low as where the drops come from; along those a drop keeps its width
    const vec2 LOW = vec2(0.9249, 0.3802);                      // cosine and sine of 0.39, as in ps2_cloud_glass
    vec3 nose = LOW.x * sea.wind.xyz + LOW.y * sea.over.xyz, up = LOW.x * sea.over.xyz - LOW.y * sea.wind.xyz;
    float to_nose = LOW.x * ahead + LOW.y * over, high = LOW.x * over - LOW.y * ahead + 0.482 * to_nose;
    vec3 thin = to_nose * (side * sea.side.xyz + 2.7 * high * (up + 0.482 * nose)) - (side * side + 2.7 * high * high) * nose;
    thin = normalize(thin - v * dot(thin, v) + 1e-5 * along);
    vec3 broad = cross(thin, v);
    lean = mat2(dot(along, thin), dot(along, broad), dot(across, thin), dot(across, broad));

    vec4 drop = vec4(0.0);
    float grown = clamp(1.6 * wet, 0.0, 1.0), many = smoothstep(0.0, 0.4, wet), rain = sea.over.w;
    whim = vec2(0.0);
    plump = kept = 0.0;
    ahead_ = 1.0 - smoothstep(0.62, 1.0, at.x);
    beat = 6.2831853 * vec2(lives(1.7), lives(2.9));
    quick = 6.2831853 * vec2(lives(9.3), lives(12.1));
    // specks: here more, there fewer.  Some stay for seconds, some for a moment, and between them it patters
    ivec2 place = ivec2(floor(at.x * vec2(cos(at.y), sin(at.y)) / 0.036));
    float crowd = rain * (0.5 + glass_hash(ivec3(place, 5)).y) * (0.6 + 0.8 * glass_hash(ivec3(place >> 1, 6)).y) * (0.7 + 0.6 * glass_hash(ivec3(place >> 2, 7)).y);
    if (rain > 0.0) {
        resting(at, 0.0104, 1.15, 0.50, 0.58 * crowd, vec2(0.05, 2.5), 911, pixel, drop);
        resting(at, 0.0087, 0.98, 0.50, 0.82 * crowd, vec2(0.75, 5.0), 912, pixel, drop);
        resting(at, 0.0110, 0.85, 0.60, 0.34 * crowd, vec2(5.0, 6.0), 913, pixel, drop);
    }
    for (int i = 0; i < 3; i++) {
        if (rain > 0.0) creeping(at, fan, 0.96, 0.021, 5.4 * rain, 1.0, vec2(0.98, 2.7), false, 3 + i, pixel, drop);
        creeping(at, fan, 3.00, 0.015, 7.6 * many, grown, vec2(0.29, 2.1), true, 6 + i, pixel, drop);
    }
    // how much of the air is clear, for the drops of rain
    float open = 1.0 - smoothstep(0.02, 0.20, sea.g_air.x), thread = torn(at, fan, wet * wet * 0.30 * (1.0 - open * sea.g_rain.w), pixel, drop) * 0.30, band = 0.0;
    if (sea.g_rain.w > 0.0) {
        float stay = sea.g_rain.w * mix(0.12, 1.0, smoothstep(0.65, 1.25, at.x));
        plump = 1.0;
        landed(at, 0.020, vec2(0.0012, 0.0042), 0.28 * stay, vec2(0.9, 5.0), 921, pixel, drop);
        landed(at, 0.040, vec2(0.0042, 0.0135), 0.22 * stay, vec2(0.35, 4.0), 922, pixel, drop);
        sizes = vec2(0.0022, 0.0130) * mix(1.0, 0.6, ahead_);
        for (int i = 0; i < 4; i++) creeping(at, fan, 1.6, 0.032, 1.9 * sea.g_rain.w, 1.0, vec2(0.65, 1.8), false, 13 + i, pixel, drop);
        sizes = vec2(0.0013, 0.0076);
        if (at.x < 1.05) for (int i = 0; i < 4; i++) creeping(at, fan, 0.75, 0.018, 8.0 * sea.g_rain.w, 1.0, vec2(1.35, 1.9), false, 23 + i, pixel, drop);
        band = torn(at, fan, 0.55 * open * sea.g_rain.w, pixel, drop);
    }
    open *= max(kept, sea.g_rain.w);
    vec2 line = shooting(at, fan, 0.42 * many, pixel);
    result += vec4(line.x * 0.33, line.y * 0.045 * blurred(uv, 4.0));
    if (band > 0.0 && drop.z <= 0.0) result += band * vec4(0.55, 0.35 * blurred(uv, 4.0));
    if (drop.z <= 0.0 && thread <= 0.0) return result;

    // where the light comes from
    vec3 from = sea.g_up.xyz + 1.2 * sea.g_sun.w * (sea.g_sun.xyz - v * dot(sea.g_sun.xyz, v));
    vec2 light = vec2(dot(from, thin), dot(from, broad));
    light /= max(length(light), 1e-3);
    // the brightest that is near, for the light the drop gathers
    vec2 to_light = normalize((thin * light.x + broad * light.y).xy + vec2(1e-5)) * vec2(pc.area.z, 1.0) * pc.area.y;
    vec3 bright = max(max(blurred(clamp(uv + 0.10 * to_light, vec2(0.0), pc.area.xy), 4.0), blurred(clamp(uv + 0.28 * to_light, vec2(0.0), pc.area.xy), 5.0)), 0.75 * sea.fog.w * sea.fog.rgb);
    // what is hardly brighter than the place itself is, without the sun, the same cloud: no light to gather
    float sun = smoothstep(0.35, 0.90, sea.g_sun.w), more = dot(bright, vec3(1.0)) / max(dot(blurred(uv, 4.0), vec3(1.0)), 1e-3);
    if (more > 1.0 && more < 2.0) bright *= mix((1.0 + (more - 1.0) * (more - 1.0)) / more, 1.0, sun);
    if (drop.z <= 0.0) return result + thread * vec4(0.55, 0.75 * bright);

    // a drop is a lens: the world upside down, squeezed at its edge; the edge itself is dark,
    // most of all away from the light, with a thin bright line opposite where the sun is out.  Where the
    // light comes from all sides, inside a cloud, only the ripples along it show, as dark strokes; they
    // tremble, and get thinner as it wears off
    vec2 p = drop.xy;
    float edge = dot(p, p);
    float shake = sin(lives(3.1) * 6.2831853 + 60.0 * whim.x) + sin(lives(5.3) * 6.2831853 + 83.0 * whim.x);
    vec3 clear = open > 0.0 ? clear_drop(v, thin, broad, p, drop.w / pixel, bright) : vec3(0.0);
    vec3 look = v - (thin * p.x + broad * p.y) * (0.03 + 0.20 * edge) * drop.z * (0.25 + 0.75 * sun) * (1.0 - open);
    vec2 to = (look.xy / look.z * sea.g_lens.xy + sea.g_lens.zw) / sea.g_area.xy * pc.area.xy;
    to = clamp(to, vec2(pc.left, 0.0) + 0.002, pc.area.xy - 0.002);
    if (textureLod(depth, to, 0.0).r <= sea.g_area.z) uv = to;
    // each has a dark side and a pale one, where the strokes run out; a small one, a dark spot
    float turn = 6.2831853 * fract(whim.x * 17.9), small = smoothstep(4.0, 2.0, 0.45 * drop.w / pixel);
    float heavy = 0.5 + 0.5 * dot(p, normalize(vec2(cos(turn), mix(0.35, 1.0, small) * sin(turn))));
    float ripple = 0.5 + 0.5 * sin((5.2 + 2.8 * smoothstep(0.0040, 0.0062, drop.w)) * p.x + 1.3 * sin(2.3 * p.y + 40.0 * whim.x) + 90.0 * whim.x + 0.50 * shake);
    float stroke = (0.50 + 0.50 * smoothstep(0.20 + 0.55 * whim.y, 0.60 + 0.45 * whim.y, ripple + 0.6 * (heavy - 0.5))) * (0.92 + 0.13 * sin(7.3 * p.y + 37.0 * whim.x - 0.5 * shake));
    float even = fract(whim.x * 23.9) < 0.40 ? smoothstep(0.0036, 0.0052, drop.w) : 0.0;                   // some large ones are even, with a dark rim
    stroke = mix(stroke * (1.0 - 0.25 * edge), 0.42 + 0.20 * ripple + 0.42 * smoothstep(0.35, 0.80, edge), even);
    stroke = mix(stroke * mix(0.52, 1.36, heavy), 1.50 * heavy * heavy + 0.14, small) * (1.0 + 0.11 * shake);
    float lit = smoothstep(1.05, 1.30, length(p - 0.45 * light)) * drop.z * sun;
    float dark = (0.22 + 0.78 * smoothstep(0.25, 0.95, length(p + 0.30 * light)) * (0.68 + 0.32 * dot(p, light)));
    dark = mix(stroke, dark * (0.7 + 0.4 * stroke), sun) * drop.z;
    // it gathers the light of all that is around, so it is darker than a cloud and paler than the deep sky or sea
    float loss = (0.80 - 0.30 * smoothstep(0.0040, 0.0068, drop.w)) * dark, cover = max(0.85 * drop.z, loss);
    vec4 all_ = vec4(min(result.x + mix(0.30 * lit + cover, 0.95 * drop.z, open), 0.95), result.yzw);
    all_.yzw += mix((cover - loss) * max(bright, 0.9 * sun * sea.fog.rgb) + 0.30 * lit * bright * (1.10 + 0.15 * sea.g_sun.w), 0.95 * drop.z * clear, open);
    result = all_;
    vec3 n = normalize(thin * p.x + broad * p.y - v * sqrt(max(1.0 - edge, 0.02)));
    result.yzw += (0.5 - 0.35 * open) * drop.z * pow(max(dot(reflect(v, n), sea.g_sun.xyz), 0.0), 60.0) * sea.g_sun.w;
    return result;
}
