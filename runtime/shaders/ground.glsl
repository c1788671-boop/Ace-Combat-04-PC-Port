// The ground close by, included by gs.frag.  The game has one dot of it for three to six metres.  Here it gets what is smaller
// than that: crowns of trees where it is green and dark, folds and stones where it is bare, drifts where there is snow, all of it
// lit by the sun.  It stays where it is on the map, and what a pixel would not show is left out.

// Trees seen from above.  p: metres east and north, wide: from one to the next, many: how much of the ground they cover.
// x: how high it is there, 0: between them, yz: which way it leans, w: a number of the tree's own.  Where two of them meet, one
// goes over into the other within a pixel or two: a hard edge would glitter.
vec4 trees(vec2 p, float wide, float many, float foot) {
    vec2 q = p / wide;
    ivec2 i = ivec2(floor(q));
    vec4 sum = vec4(0.0);
    float all = 1e-6, hard = 24.0 / (1.0 + 40.0 * foot / wide);
    for (int k = 0; k < 9; k++) {
        ivec2 c = i + ivec2(k % 3 - 1, k / 3 - 1);
        float a = 256.0 * sea_hash(c), b = 256.0 * fract(a), e = 256.0 * fract(b);
        if (floor(a) / 256.0 > many) continue;
        float r = 0.36 + 0.42 * floor(e) / 256.0;
        vec2 d = (q - vec2(c) - 0.1 - 0.8 * vec2(floor(b) / 256.0, fract(e))) / r;
        float h = 1.0 - dot(d, d);
        if (h <= 0.0) continue;
        h = sqrt(h) * (0.55 + 0.45 * r / 0.78);
        float w = exp2(hard * h) - 1.0;
        sum += w * vec4(h, d, fract(41.0 * fract(b)));
        all += w;
    }
    return sum / all;
}

// Folds from `wide` metres down that run in no direction of their own.  x: height, yz: slope.
vec3 folds(vec2 p, float wide, float foot) {
    vec3 sum = vec3(0.0);
    vec2 u = vec2(1.0, 0.0);        // each grid is turned, so that none shows
    float part = 1.0;
    for (int k = 0; k < 5; k++) {
        float seen = 1.0 - smoothstep(0.10, 0.33, foot / wide);
        if (seen <= 0.0) break;
        vec2 q = vec2(dot(p, u), dot(p, vec2(-u.y, u.x))) / wide + 17.0 * float(k);
        vec3 n = k == 0 ? sea_wave(0.7 * q) : sea_noise(q);         // far away only the widest are left, whose squares would show
        sum += seen * vec3(part * (n.x - 0.5), n.y * u + n.z * vec2(-u.y, u.x));
        u = vec2(0.8 * u.x - 0.6 * u.y, 0.8 * u.y + 0.6 * u.x);
        part *= 0.7;
        wide *= 0.41;
    }
    return sum;
}

// c: the game's colour of the ground; from: metres from the camera, east, north and up; normal: which way it faces; foot: metres a
// pixel covers; mixed: how much its dots differ around there, against their mean: woods do, meadows do not; sun: how much gets there.
vec3 close_ground(vec3 c, vec3 from, vec3 normal, float foot, float mixed, float sun) {
    if (foot > 4.0) return c;
    // down a steep side the pattern runs on, instead of being drawn out
    float steep = smoothstep(0.75, 0.45, normal.z), y = dot(c, LUMA), most = max(max(c.r, max(c.g, c.b)), 0.02);
    vec2 p = sea.eye.xy + from.xy + steep * normalize(normal.xy + 1e-5) * (sea.eye.z + from.z);
    float leafy = (c.g - max(0.97 * c.r, c.b)) / most, green = smoothstep(0.02, 0.12, leafy) * (1.0 - smoothstep(0.40, 0.55, y)) * (1.0 - steep);
    float snow = smoothstep(0.42, 0.62, y) * (1.0 - smoothstep(0.12, 0.30, 1.0 - min(c.r, min(c.g, c.b)) / most));
    snow = max(snow, smoothstep(0.10, 0.25, (c.b - c.r) / most)) * (1.0 - steep);       // or it is blue: in the shade, or by night
    vec3 to = normalize(sea.shine.xyz + vec3(0.0, 0.0, 1e-3)), f = folds(p, 11.0, foot);
    float bare = 1.0 + (1.0 - 0.25 * smoothstep(0.30, 0.55, y)) * (0.30 * sun * dot(f.yz, -to.xy) + 0.45 * f.x);
    if (snow > 0.0) {       // drifts, and here and there ripples across the wind
        vec3 wide = folds(p + 400.0, 38.0, max(foot, 3.0));
        vec3 fine = folds(vec2(0.32 * p.x + 0.24 * p.y, 0.8 * p.y - 0.6 * p.x) + 2.0 * f.x, 3.6, max(foot, 0.12));
        float gust = smoothstep(0.45, 0.80, sea_noise(p / 90.0).x);
        bare = mix(bare, 1.0 + sun * dot(0.04 * wide.yz + 0.025 * f.yz + 0.04 * gust * fine.yz, -to.xy), snow);
    }
    float much = bare, seen = green * (1.0 - smoothstep(0.6, 2.0, foot));
    if (seen > 0.0) {
        float off = smoothstep(40.0, 260.0, length(from)), top = 0.0;
        float wood = green * max(smoothstep(0.09, 0.14, 0.5 * leafy + 0.22 - y), smoothstep(0.10, 0.18, mixed));
        if (off > 0.0) {
            vec2 bent = p + 1.1 * f.yz + 1.5 * f.x;     // no crown is round
            vec4 tree = trees(bent, 8.5, 0.95 * wood, foot), bush = trees(bent + 31.0, 4.0, 0.10 * green + 0.65 * wood, foot);
            bush.x *= 0.45;
            tree = mix(tree, bush, smoothstep(-0.05 - 0.2 * foot, 0.05 + 0.2 * foot, bush.x - tree.x));
            vec3 n = normalize(vec3(tree.yz + 0.35 * f.yz, 0.35 + sqrt(max(1.0 - dot(tree.yz, tree.yz), 0.0))));
            float crown = (0.42 + 1.25 * sun * max(dot(n, to), 0.0)) * (0.75 + 0.5 * tree.w) * (1.0 + 0.7 * f.x), under = mix(bare, 0.40 + 0.3 * f.x, wood);
            top = mix(under, crown, smoothstep(0.0, 0.25 + 0.3 * foot, tree.x));
        }
        if (off < 1.0) {        // right before the camera, crowns seen from above would be painted discs: leaves without an outline
            vec3 leaves = folds(p + 90.0, 5.0, max(foot, 0.10));
            top = mix(0.80 + 0.55 * leaves.x + 0.12 * sun * dot(leaves.yz, -to.xy), top, off);
        }
        much = mix(much, top, seen);
    }
    return c * mix(1.0, clamp(much, 0.1, 2.2), 1.0 - smoothstep(2.0, 4.0, foot));
}
