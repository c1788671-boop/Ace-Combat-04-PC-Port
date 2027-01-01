// The ground close by, included by gs.frag.  The game has one dot of it for three to six metres.  Here it gets what is smaller
// than that: crowns of trees where it is green and dark, folds and stones where it is bare, drifts where there is snow, all of it
// lit by the sun.  It stays where it is on the map, and what a pixel would not show is left out.

// The tree of a square, all in steps from one to the next.  xy: where it stands, z: how far its crown reaches, 0: there is none,
// w: a number of its own.  None reaches more than REACH beyond its square.  Where there are fewer of them they get smaller before they are
// gone, as `many` is that of the pixel and not of the place where the tree stands, and would cut it off along an edge.
const float CROWN = 0.76, REACH = 0.85, APART = 7.2;        // APART: metres from one to the next
vec4 tree_of(ivec2 c, float many) {
    float a = 256.0 * sea_hash(c), b = 256.0 * fract(a), e = fract(b);
    return vec4(vec2(c) + 0.05 + 0.9 * vec2(floor(b) / 256.0, fract(97.0 * e)), (CROWN - 0.20 * fract(17.0 * e)) * smoothstep(0.0, 0.3, 1.3 * many - floor(a) / 256.0), fract(41.0 * e));
}

// Trees seen from above.  p: metres east and north, wide: from one to the next, many: how much of the ground they cover.
// x: how high it is there, 0: between them, yz: which way it leans, w: a number of the tree's own.  Where two of them meet, one
// goes over into the other within a pixel or two: a hard edge would glitter.
vec4 trees(vec2 p, float wide, float many, float foot) {
    vec2 q = p / wide;
    ivec2 i = ivec2(floor(q));
    vec4 sum = vec4(0.0);
    float all = 1e-6, hard = 24.0 / (1.0 + 40.0 * foot / wide);
    for (int k = 0; k < 9; k++) {
        vec4 t = tree_of(i + ivec2(k % 3 - 1, k / 3 - 1), many);
        if (t.z <= 0.05) continue;
        vec2 d = (q - t.xy) / t.z;
        float h = 1.0 - dot(d, d);
        if (h <= 0.0) continue;
        h = sqrt(h * t.z / CROWN);
        float w = exp2(hard * h) - 1.0;
        sum += w * vec4(h, d, t.w);
        all += w;
    }
    return sum / all;
}

// Numbers of a cube of the air, 0 to 1.  c: its place times EACH.  Large numbers take long to multiply, so as few of them as will do.
const uvec3 EACH = uvec3(1597334673u, 3812015801u, 2798796415u);
float any_one(uvec3 c) {
    return float((c.x ^ c.y ^ c.z) * 1597334673u >> 8u) * (1.0 / 16777216.0);
}
vec3 any_of(uvec3 c) {
    uint n = (c.x ^ c.y ^ c.z) * 1597334673u;
    n = (n ^ n >> 15u) * 2246822519u;
    return vec3(uvec3(n >> 22u, n >> 12u, n >> 2u) & 1023u) * (1.0 / 1024.0);
}

// Lumps in the air.  x: 0 to 1, yzw: how it grows.
vec4 lumps(vec3 p) {
    vec3 f = fract(p), u = f * f * (3.0 - 2.0 * f), du = 6.0 * f * (1.0 - f);
    uvec3 i = uvec3(ivec3(floor(p))) * EACH, o = i + EACH;
    float a = any_one(i), b = any_one(uvec3(o.x, i.yz)), c = any_one(uvec3(i.x, o.y, i.z)), d = any_one(uvec3(o.xy, i.z));
    float e = any_one(uvec3(i.xy, o.z)), g = any_one(uvec3(o.x, i.y, o.z)), h = any_one(uvec3(i.x, o.yz)), k = any_one(o);
    float k1 = b - a, k2 = c - a, k3 = e - a, k4 = a - b - c + d, k5 = a - c - e + h, k6 = a - b - e + g, k7 = b + c + e + k - a - d - g - h;
    return vec4(a + k1 * u.x + k2 * u.y + k3 * u.z + k4 * u.x * u.y + k5 * u.y * u.z + k6 * u.z * u.x + k7 * u.x * u.y * u.z,
                du * vec3(k1 + k4 * u.y + k6 * u.z + k7 * u.y * u.z, k2 + k5 * u.z + k4 * u.x + k7 * u.z * u.x, k3 + k6 * u.x + k5 * u.y + k7 * u.x * u.y));
}

// Leaves in the air, each looks its own way: xyz.  w: how far it is to the middle of the nearest one.  One goes over into the next: a hard
// edge would glitter.
vec4 leaves_at(vec3 p) {
    vec3 i = floor(p - 0.5), at = p - i - 0.5;
    uvec3 c = uvec3(ivec3(i)) * EACH;
    vec4 sum = vec4(0.0);
    float all = 1e-6;
    for (int k = 0; k < 8; k++) {
        uvec3 o = uvec3(k & 1, k >> 1 & 1, k >> 2);
        vec3 r = any_of(c + o * EACH), d = at - vec3(o) - 0.8 * (r - 0.5);
        float off = dot(d, d), w = exp2(-16.0 * off);
        sum += w * vec4(2.0 * fract(31.0 * r) - 1.0, sqrt(off));
        all += w;
    }
    return sum / all;
}

// How bright the game's light is.
float light_here() { return max(dot(v_color.rgb, LUMA), 0.05); }

// Bunches of leaves side by side, each a small dome.  x: how far it comes out there, 0 between them, yzw: which way it faces.
vec4 bunches(vec3 p) {
    vec3 i = floor(p - 0.5), at = p - i - 0.5;
    uvec3 c = uvec3(ivec3(i)) * EACH;
    vec4 one = vec4(0.0, 0.0, 0.0, 9.0);
    for (int k = 0; k < 8; k++) {
        uvec3 o = uvec3(k & 1, k >> 1 & 1, k >> 2);
        vec3 any = any_of(c + o * EACH), d = at - vec3(o) - 0.8 * (any - 0.5);
        float off = dot(d, d) * (0.7 + 1.1 * fract(13.0 * any.x));      // no two as large
        if (off < one.w) one = vec4(d, off);
    }
    return vec4(max(1.0 - 1.3 * one.w, 0.0), one.xyz);
}

// How green a colour is, and from 0 to 1 whether that is leaves: rock and dry ground are a little green too.
float greenness(vec3 c) { return (c.g - max(0.97 * c.r, c.b)) / max(max(c.r, max(c.g, c.b)), 0.02); }
// In country with woods (sea.shine.w) what is dark in the game's picture is wood too, bare or in the shade, and brownish.  Dark water is blue, or
// far browner than any wood: the river in the canyon of mission 10.  But where no wood is green (2, see GREEN_KNOWN in ps2_video.c) they may be as red
// as rust.  x: how much of a wood of that kind it is, y: how much of that river
vec2 dark_brown(vec3 c) {
    float brown = (c.r - c.b) / max(max(c.r, max(c.g, c.b)), 0.02), river = sea.shine.w > 1.5 ? 0.0 : smoothstep(0.42, 0.50, brown);
    return min(sea.shine.w, 1.0) * (1.0 - smoothstep(0.19, 0.25, dot(c, LUMA) / light_here())) * vec2(smoothstep(0.02, 0.10, brown) * (1.0 - river), river);
}
// And where all of it is as blue as it is green (3: mission 1), and bluer on the dark side of a hill.  Streets and roofs are brighter.
float blue_green(vec3 c) {
    float most = max(max(c.r, max(c.g, c.b)), 0.02), y = dot(c, LUMA) / light_here(), blue = mix(0.85, 0.50, smoothstep(0.08, 0.16, y));
    return sea.shine.w < 2.5 ? 0.0 : smoothstep(0.04, 0.12, (c.g - c.r) / most) * (1.0 - smoothstep(blue, blue + 0.12, (c.b - c.r) / most)) * (1.0 - smoothstep(0.26, 0.32, y));
}
bool only_green = false;                // on an airfield and in a town nothing else is a tree
float leafy(vec3 c) {
    float green = greenness(c), least = smoothstep(0.065, 0.10, green);
    if (only_green) return least;
    // where no wood is green, its sunny side is brighter than that, but still a little greener than dry ground
    if (sea.shine.w > 1.5 && sea.shine.w < 2.5) least = max(least, smoothstep(-0.01, 0.03, green) * (1.0 - smoothstep(0.34, 0.42, dot(c, LUMA) / light_here())));
    return max(least, max(dark_brown(c).x, blue_green(c)));
}

vec2 dots_at = vec2(0.0);               // where in its picture this place of the ground is looked up,
mat2 dots_per_metre = mat2(0.0);        // and how far away from that a metre to the east and one to the north are
bool dots_open = false;                 // the picture says itself where there is water
bool dots_town = false;                 // houses stand there, and much of what is dark is the shade beside them
vec4 dots_within = vec4(0.0);           // the first dots and the last of this tile: a picture has 8 x 8 of them side by side, and those beside it lie elsewhere
vec2 dots_all = vec2(1.0);              // how many dots the whole picture has.  One from a texture pack is finer, and may be of this tile alone:
float dots_level = 0.0;                 // on this level of it a dot is as large as the game's
float bunched = 0.0;                    // 1 where a tree is so near that its bunches of leaves are seen
float between = 0.0;                    // how deep between those the place is that trees_met has found,
vec3 leaves_on = vec3(0.0);             // and where that is without them: from one leaf to the next they go up and down too steeply, and would show as rings
const float OWN = 500.0;                // metres: closer by trees.frag draws all of them, each triangle those of its own.  And where one looks almost
const float FLAT = 0.07, FLAT_TO = 1500.0;      // along the ground, so many metres down for each, as far as this: from one pixel to the next it would skip whole trees there
#ifdef TREES
vec3 in_at = vec3(0.0);                 // the same for how far it is into its triangle from each side: 1 in the corner across, below 0 outside,
mat2x3 in_per_metre = mat2x3(0.0);
vec3 in_least = vec3(-1e9), in_most = vec3(1e9);        // up to where the trees there count,
vec3 in_from = vec3(-1e9);              // and as far as they reach

// How many metres a line of sight, v, has been above ground that counts when it gets to it.
float over_it(vec3 v) {
    vec3 back = in_per_metre * v.xy, room = mix(vec3(1e4), max(in_at - in_from, 0.0) / max(back, 1e-6), greaterThan(back, vec3(1e-6)));
    return min(room.x, min(room.y, room.z));
}

// Whether what grows there is the business of another triangle.
bool elsewhere(vec2 off) {
    vec3 at = in_at + in_per_metre * off;
    return any(lessThan(at, in_least)) || any(greaterThan(at, in_most));
}
#endif

// The houses of a town, see house_met: metres from the ground to their highest ridge, and how steep their roofs are, if they are not flat.
const float HOUSES = 8.4, PITCH = 0.55;

// What ps2_land_built says of a tile: 0: it is not built over, 1 to 2: it is, and how far its streets are turned from the east to the north, as a part
// of a right angle; 3: lamps light them; HOUSED and more: the same as from 1 on, and houses stand there; the same below 0: not far from there, where
// only some stand by themselves.
const float HOUSED = 5.0, A_TILE = 2048.0 / 4.92;       // metres
// Whether only what is green there is a tree: where towns and airfields are in mission 1, whose roofs and runways are as blue as its woods.  Farther than
// built_there says.  place: metres on the map.
bool bare_there(vec2 place) {
    ivec2 tile = ivec2(floor(place / A_TILE)) & 31;
    return (sea.l_bare[tile.y >> 2][tile.y & 3] >> tile.x & 1u) != 0u;
}
float built_there(ivec2 tile) { return sea.l_built[(tile.y & 15) * 4 + (tile.x >> 2 & 3)][tile.x & 3]; }

// How much of a tile's place is water, by how much of it covers what is below.
float open_water(float a) { return 1.0 - smoothstep(0.55, 0.92, a); }

#ifndef GROW
// Around the camera all tiles lie side by side (woods_follow in ps2_video.c): one alone does not know what is beside it, and at its edge the shade of a
// tree would end, and a wood.  What grows there, as grow.frag has found it, and the game's pictures themselves.
layout(set = 2, binding = 4) uniform sampler2D woods;
layout(set = 2, binding = 5) uniform sampler2D around;
layout(set = 2, binding = 6) uniform sampler2D any_woods;       // whether a tree may stand there or up to SPARE metres beside it, to the east and north as well
vec2 place_at = vec2(0.0);              // where the place is that dots_at is that of: metres east and north on the map
bool woods_there(vec2 place) { return max(abs(place.x - sea.eye.x), abs(place.y - sea.eye.y)) < sea.l_woods.y; }
#endif

vec4 dot_of(vec2 at) {
    vec2 own = clamp(at, dots_within.xy, dots_within.zw);
#ifndef GROW
    if (own != at) {        // the next tile has another picture, and that says what is there.  As fine as the game's dots one from a texture pack is the same
        vec2 place = place_at + inverse(dots_per_metre) * (at - dots_at);
        if (woods_there(place)) return textureLod(around, fract(place * sea.l_woods.x), 0.0) * v_color;
    }
#endif
    return textureLod(tex, (own + 0.5) / dots_all, dots_level) * v_color;
}
#ifndef GROW
// The game's own picture of a tile ends half a dot before the tile does, and the next one begins half a dot later: between them there is a step, as straight
// as a ruler.  In a texture pack they go over into each other.
vec3 to_next_tile(vec3 c) { return dots_level > 0.0 || clamp(dots_at, dots_within.xy, dots_within.zw) == dots_at ? c : dot_of(dots_at).rgb; }
#endif

// Five dots of the game's picture of the ground: one, and four about it, ten metres and more away.
struct Dots {
    vec3 mean;          // their colour
    vec4 leaves;        // the sum of those that are green, and how many are
    float mixed;        // how much they differ from their mean, in parts of it
    float second;       // the same for the one of the four that is second closest to the first: hardly at all beside a path or a hedge
};

Dots dots_about(vec2 at, vec3 c) {
    Dots d;
    d.mean = c;
    d.leaves = leafy(c) * vec4(c, 1.0);
    vec4 v;
    for (int i = 0; i < 4; i++) {
        vec3 one = dot_of(at + vec2(i < 2 ? 2.5 : -2.5, (i & 1) == 0 ? 2.5 : -2.5)).rgb;
        v[i] = dot(one, LUMA);
        d.mean += one;
        d.leaves += leafy(one) * vec4(one, 1.0);
    }
    d.mean *= 0.2;
    float y = dot(c, LUMA), m = dot(d.mean, LUMA), part = 1.0 / max(m, 0.01);
    d.mixed = 0.2 * part * (abs(y - m) + dot(abs(v - m), vec4(1.0)));
    v = abs(v - y);
    d.second = part * min(max(min(v.x, v.y), min(v.z, v.w)), min(max(v.x, v.y), max(v.z, v.w)));
    return d;
}

// What is made of a tile's own picture is another pattern on the next one.  So it is lost towards the edge: 0 there, 1 from one and a half dots away on.
float far_from_edge() {
    vec2 d = min(dots_at - dots_within.xy, dots_within.zw - dots_at) + 0.5;
    return smoothstep(0.0, 1.5, min(d.x, d.y));
}
// The tile's picture `finer` times as fine: how much brighter or darker that is than what is around it, in parts of that.  It is mirrored where the
// tile ends, so there is no seam in it.  one: metres from one of its dots to the next, foot: metres a pixel covers.
float again(vec2 at, float finer, float one, float foot) {
    float seen = (1.0 - smoothstep(0.3, 0.9, foot * finer / one)) * far_from_edge();
    if (seen <= 0.0) return 0.0;
    vec2 size = dots_within.zw - dots_within.xy, q = dots_within.xy + (1.0 - abs(1.0 - 2.0 * fract(0.5 * finer * (at - dots_within.xy) / size))) * size;
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 4; i++) sum += dot_of(q + vec2(i < 2 ? 2.0 : -2.0, (i & 1) == 0 ? 2.0 : -2.0)).rgb;
    float y = dot(dot_of(q).rgb, LUMA), m = 0.2 * (dot(sum, LUMA) + y);
    return seen * clamp((y - m) / max(m, 0.02), -1.0, 1.0);
}

// Woods are darker than meadows and fields in those pictures.  Where the sun lies on them they may be as bright, but not as green, and they are
// uneven all over.  bright: how bright it is there in the picture, without the mission's light.
float wood_of(Dots d, float bright) {
    float uneven = smoothstep(0.05, 0.10, d.second) * smoothstep(0.08, 0.12, d.mixed) * (1.0 - smoothstep(0.10, 0.13, greenness(d.mean)));
    return max(1.0 - smoothstep(0.24, 0.30, bright), uneven * (1.0 - smoothstep(0.36, 0.44, bright)));
}

// Where a vehicle or a building stands nothing grows, or trees would come out of its roof.  One bit for each square of 8 metres around the
// camera (ps2_video.c).  p: metres east and north.
bool taken(vec2 p) {
    if (max(abs(p.x - sea.eye.x), abs(p.y - sea.eye.y)) > 1000.0) return false;
    ivec2 c = ivec2(floor(p / 8.0)) & 255;
    int word = c.y * 8 + (c.x >> 5);
    return (sea.taken[word >> 2][word & 3] >> (c.x & 31) & 1u) != 0u;
}
// How much of a clearing a place is, 0 to 1: 0 at the edge of those squares, all of it some metres farther in, and uneven between, as their edge is as
// straight as a ruler.
float cleared(vec2 p) {
    vec2 q = p / 8.0, f = fract(q) - 0.5;
    mat3x2 part = mat3x2(0.5 * (0.5 - f) * (0.5 - f), 0.75 - f * f, 0.5 * (0.5 + f) * (0.5 + f));
    float much = 0.0;
    for (int k = 0; k < 9; k++) if (taken(p + 8.0 * vec2(k % 3 - 1, k / 3 - 1))) much += part[k % 3].x * part[k / 3].y;
    much = 2.0 * much - 1.0;
    if (much <= 0.0) return 0.0;
    return smoothstep(0.0, 0.9, much + min(much, 1.0 - much) * (sea_noise(p / 5.0).x + sea_noise(p / 2.1).x - 1.0));
}
// Whether a tree is gone for it.  t: as from tree_of.  They do not end in a row: each is asked for up to 4 metres beside where it stands.
bool felled(vec4 t) { return taken(t.xy * APART + 7.8 * (fract(vec2(11.0, 23.0) * t.w) - 0.5)); }

// What grows at a place of the game's picture.  rgb: its colour, w: how much of a wood it is.
vec4 grows_at(vec2 at) {
    vec4 here = dot_of(at);
    vec3 c = here.rgb;
    Dots d = dots_about(at, c);
    float y = dot(c, LUMA), m = dot(d.mean, LUMA), light = light_here(), track = (1.0 - leafy(c)) * smoothstep(1.10, 1.35, y / max(m, 0.01));
    // a dark dot between meadows is a tree of its own, or one of a row, and a bright one in a wood is none
    float own = 1.0 - smoothstep(0.16, 0.22, y / light), wood = wood_of(d, m / light) * (1.0 - smoothstep(1.3, 1.7, y / max(m, 0.24 * light)));
    // the colour of what is green there, as bright as all of it is; but beside a meadow a tree is not as bright as that
    vec3 green = mix(d.mean, d.leaves.rgb / max(d.leaves.a, 0.01), smoothstep(0.5, 1.5, d.leaves.a));
    if (sea.shine.w > 1.5) {
        m = min(m, (sea.shine.w > 2.5 ? 1.35 : 1.9) * dot(green, LUMA));        // those are as dark as what is around them is bright
        // and what is olive there would be golden in the light of the sun.  But in autumn they are brown, or as red as rust
        green *= sea.shine.w > 2.5 ? vec3(1.07, 1.0, 0.93) : mix(vec3(0.88, 1.0, 0.94), vec3(1.0), smoothstep(0.04, 0.16, (green.r - green.g) / max(max(green.r, green.g), 0.02)));
    }
    green *= min(m, mix(0.24 * light, max(m, 0.24 * light), wood)) / max(dot(green, LUMA), 0.01);
    float dry = dots_open ? 1.0 - open_water(here.a) : 1.0, sure = smoothstep(0.25, 0.65, max(leafy(d.mean), smoothstep(1.2, 2.4, d.leaves.a)));
    if (sea.shine.w > 1.5 && sea.shine.w < 2.5) sure = max(sure, 0.7 * dark_brown(c).x);       // dry grass with single ones on it
    if (dots_town) sure *= mix(0.25, 0.65, smoothstep(2.5, 4.8, d.leaves.a));
    return vec4(green, sure * max(wood, own) * (1.0 - track) * dry * (1.0 - dark_brown(c).y));
}

#ifndef GROW
// The same `off` metres from here.
vec4 grown_there(vec2 off) {
    vec2 place = place_at + off;
    if (woods_there(place)) return textureLod(woods, fract(place * sea.l_woods.x), 0.0);
    if (bare_there(place)) return vec4(0.0);
    return textureLod(grown, (clamp(dots_at + dots_per_metre * off, dots_within.xy, dots_within.zw) + 0.5) / vec2(textureSize(grown, 0)), 0.0);
}
// Whether a tree may stand there, `off` metres from here, or near it.
const float SPARE = 19.5;
bool any_at(vec2 off) {
    vec2 place = place_at + off;
    return !woods_there(place) || textureLod(any_woods, fract(place * sea.l_woods.x), 0.0).x > 0.0;
}
// How many looks a line so long takes: one is enough for 27 metres of it, which is all most lines of sight need in open country.  None is longer than FLAT_TO.
float looks(vec2 along) { return clamp(ceil(length(along) / (2.0 * (SPARE - REACH * APART))), 1.0, 64.0); }
// Whether any may reach a line that goes from a to b.
bool any_near(vec2 a, vec2 b) {
    float n = looks(b - a);
    for (float k = 0.5; k < n; k += 1.0) if (any_at(mix(a, b, k / n))) return true;
    return false;
}
// The same, and from where to where on it there may be one, in parts of its length: 1 to 0 if there is none.
vec2 any_from_to(vec2 a, vec2 b) {
    float n = looks(b - a), i = 0.0, k = n;
    while (i < n && !any_at(mix(a, b, (i + 0.5) / n))) i += 1.0;
    if (i == n) return vec2(1.0, 0.0);
    while (k > i + 1.0 && !any_at(mix(a, b, (k - 0.5) / n))) k -= 1.0;
    return vec2(i, k) / n;
}
// Whether there may be a tree.
float green_there(vec2 off) { return woods_there(place_at + off) ? grown_there(off).w : leafy(dot_of(dots_at + dots_per_metre * off).rgb); }
vec4 growth(vec2 off) {
    vec4 c = grown_there(off);
    return vec4(c.rgb * c.rgb * light_here(), c.a);
}

// Seen from the side a bough ends in bunches of leaves with air between them, and close by in single leaves, which do not stand in rows.  0: there is
// one, up to 1: there is none.
float no_leaf(vec3 at, float bunched) {
    vec3 bit = at * (bunched > 0.5 ? 9.0 : 3.1);
    if (bunched > 0.5) bit += 0.45 * sin(1.7 * bit.yzx) + 0.35 * sin(2.9 * bit.zxy + 1.0);
    vec3 c = floor(bit), any = any_of(uvec3(ivec3(c)) * EACH);
    return bunched > 0.5 ? max(0.7 * any.x, smoothstep(0.25, 0.60, length(bit - c - 0.5 - 0.4 * (any - 0.5)))) : any.x;
}

// The bough j of a tree, in parts of how far its crown reaches.  xyz: where its middle is, from that of the crown, w: how far it reaches.
// any: numbers of the tree's own; u: the way it goes out, turned to that of the next one.
vec4 bough(vec3 any, int j, inout vec2 u) {
    if (j == 0) return vec4(0.48 * any.xy - 0.24, 0.36 + 0.08 * any.z, 0.54);
    u = vec2(0.5 * u.x - 0.866 * u.y, 0.5 * u.y + 0.866 * u.x);
    vec3 x = fract(any * (3.7 + 5.3 * float(j)));
    return vec4((0.42 + 0.10 * x.x) * u, 0.40 * x.y - 0.26, 0.44 + 0.10 * x.z);
}

// How high a tree may be that stands at p.  The camera never gets into one, and the wings of what flies right before it are not among the leaves: the
// nearest are so much lower than it is, and 38 metres away they are as high as they are.  over: how high it is above the ground there, z: at its own
// place, xy: how much that changes with each metre east and north.
const float BELOW = 6.0;
float room_for(vec2 p, vec3 over) {
    p -= sea.eye.xy;
    return max(over.z - BELOW + dot(over.xy, p), 0.0) + 0.6 * max(length(p) - 20.0, 0.0);
}
const vec3 ALL = vec3(0.0, 0.0, 1e3);       // nothing is in their way
float high_of(float own, float tall) { return tall * (0.60 + 0.40 * fract(7.0 * own)); }
float sparse = 1.0;     // the steeper a side is, the fewer stand on it: in parts of those on level ground
float too_steep(float up) { return smoothstep(0.72, 0.56, up); }        // how many do not.  up: how much of the way it faces is up
// Among houses there are gardens, and no tree is higher than a house: in parts of how high it would be in a wood.  place: metres on the map.
float gardens(vec2 place) { return built_there(ivec2(floor(place / A_TILE))) >= HOUSED ? 0.6 : 1.0; }

// The same trees standing on the ground, each crown made of seven boughs.  A line of sight goes back from p, by `way` with each step: the most steps
// between top and low where it touches one of them.  z is metres above the ground.  Down on it from above a step is one metre up.
// here: the place that dots_at is that of; tall: how high the highest trees are, over: as in room_for; pixel: metres it covers at p, and how many more
// with each step; uneven: how much so the boughs of the nearest are, -1: only how far it is to there, -2: in y how much of the light on that line they
// all take.  met: that place, if it is farther up than what was met before.  x: how many steps, yzw: which way it faces there; crown: where the middle
// of that one is, and how far it reaches; whose: the square of the tree, and its bough; leaves: their colour, and a number of the tree's own.
void trees_met(vec3 p, vec3 way, float top, float low, vec2 here, float tall, vec3 over, vec2 pixel, float uneven, inout vec4 met, inout vec4 crown,
               inout ivec3 whose, inout vec4 leaves) {
    vec2 q = p.xy / APART, up = way.xy / APART;
    bool x = abs(up.x) > abs(up.y);         // it goes from square to square along this axis, down from the top
    vec2 along = x ? vec2(q.x, up.x) : vec2(q.y, up.y), across = x ? vec2(q.y, up.y) : vec2(q.x, up.x);
    float a = dot(way, way), turned = along.y < 0.0 ? -1.0 : 1.0, start = turned * along.x, each = max(abs(along.y), 1e-3);
    float within = uneven < 0.0 ? 0.75 : 1.3;       // the square of how far a crown can reach, in parts of r
    int c = int(floor(start + each * top + REACH)), last = max(int(floor(start + each * low - REACH)), c - (way.z < 1.0 ? 32 : 24));
    for (; c >= last; c--) {
        // the trees of these squares are touched only from REACH before them to REACH behind
        float h1 = min((float(c) + 1.0 + REACH - start) / each, top), h0 = max((float(c) - REACH - start) / each, low);
        if (h1 <= met.x) break;
        float y1 = across.x + across.y * h1, y0 = across.x + across.y * h0;
        int n = turned > 0.0 ? c : -c - 1;
        for (int k = int(floor(min(y0, y1) - REACH)); k <= int(floor(max(y0, y1) + REACH)); k++) {
            ivec2 i = x ? ivec2(n, k) : ivec2(k, n);
            vec4 t = tree_of(i, 1.0);
#ifdef TREES
            if (elsewhere(t.xy * APART - here)) continue;
#endif
#ifdef TOWN
            float high = min(high_of(t.w, tall) * gardens(t.xy * APART), room_for(t.xy * APART, over)), r = min(t.z * APART, 0.83 * high);
#else
            float high = min(high_of(t.w, tall), room_for(t.xy * APART, over)), r = min(t.z * APART, 0.83 * high);      // a low one is a bush, and not a disc on the ground
#endif
            if (high < 0.3) continue;
            vec3 m = vec3(p.xy - t.xy * APART, p.z + r - high);
            float b = dot(m, way), d = b * b - a * (dot(m, m) - within * r * r);
            if (d <= 0.0 || sqrt(d) - b <= a * met.x || felled(t)) continue;
            // whether it is there at all is up to the ground it stands on.  At the edge of a wood they are smaller
            vec4 ground = growth(t.xy * APART - here);
            float grown = smoothstep(0.0, 0.3, 1.25 * ground.w * sparse - fract(13.0 * t.w));
            if (grown < 0.1) continue;
            r *= 0.5 + 0.5 * grown;
            high *= 0.5 + 0.5 * grown;
            m.z = p.z + r - high;
            if (uneven < 0.0) {     // for a shadow a ball will do
                b = dot(m, way);
                d = b * b - a * (dot(m, m) - 0.75 * r * r);
                if (uneven > -1.5) {
                    if (d > 0.0) met.x = max(met.x, (sqrt(d) - b) / a);
                } else {            // light falls through its edge, which is as uneven as the crown is
                    vec2 on = p.xy - way.xy * dot(p.xy, way.xy) / (1.0 + a);
                    d = clamp(d / (0.75 * a * r * r), 0.0, 1.0);
                    met.y = 1.0 - (1.0 - met.y) * (1.0 - smoothstep(0.0, 0.6, d + min(3.0 * d, 1.0) * (1.1 * sea_noise(on * 0.9).x + 0.5 * sea_noise(on * 2.3).x - 0.8)));
                }
                continue;
            }
            vec2 u = vec2(cos(6.2832 * t.w), sin(6.2832 * t.w));
            vec3 any = any_of(uvec3(i, 0) * EACH);
            float each_one = pixel.x - pixel.y * b / a, rough = uneven * (1.0 - smoothstep(0.35, 0.80, each_one)), bunched = 1.0 - smoothstep(0.05, 0.12, each_one);
            for (int j = 0; j < 7; j++) {
                vec4 one = bough(any, j, u);
                vec3 o = m - r * one.xyz;
                float ball = r * one.w, e = dot(o, way), s = dot(o, o), most = ball * (1.0 + 0.5 * rough);
                d = e * e - a * (s - most * most);
                if (d <= 0.0 || sqrt(d) - e <= a * met.x) continue;
                vec4 lump = vec4(0.5, 0.0, 0.0, 0.0);
                vec3 leaves_there;
                if (rough > 0.0) {      // seen from the side the edge is torn
                    float mid = -e / a, edge = 1.0 - d / (a * most * most), h = (sqrt(d) - e) / a, gone = -1.0;
                    if (edge > 1.0 - 0.9 * rough) {
                        gone = no_leaf(p + way * mid, bunched);
                        if (edge > 1.0 - 0.9 * rough * gone) continue;
                    }
                    vec3 on = mix(p + way * h, p + way * mid, smoothstep(0.5, 1.0, edge)), beside = o + way * mid;
                    float reach = length(beside), deep = 0.0;
                    leaves_there = on;
                    if (reach > ball) {     // what stands out there is as uneven as its edge right below, or leaves would float beside it without a twig
                        float e = ball * ball / (most * most);
                        on = p + way * mid + beside * (ball / reach - 1.0) + way / sqrt(a) * (1.0 - smoothstep(0.5, 1.0, e)) * sqrt(1.0 - e) * most;
                    }
                    lump = lumps(on * 1.3);
                    if (bunched > 0.0) {
                        vec4 one = bunches(on * 1.7);
                        deep = bunched * (1.0 - one.x);
                        lump = mix(lump, vec4(0.8 * lump.x + 0.40 * one.x - 0.1, 0.8 * lump.yzw - 1.1 * one.yzw), bunched);
                    }
                    ball *= 1.0 + rough * (lump.x - 0.5);
                    d = e * e - a * (s - ball * ball);
                    if (d <= 0.0 || sqrt(d) - e <= a * met.x) continue;
                    edge = 1.0 - d / (a * ball * ball);
                    if (bunched > 0.5 && edge > 0.65) {     // and where it ends sooner
                        if (gone < 0.0) gone = no_leaf(p + way * mid, bunched);
                        if (edge > 1.0 - 0.35 * gone) continue;
                    }
                    between = deep;
                    leaves_on = leaves_there;
                }
                met.x = (sqrt(d) - e) / a;
                if (rough <= 0.0) leaves_on = p + way * met.x;
                met.yzw = normalize((o + way * met.x) / ball - 0.9 * rough * lump.yzw);
                crown = vec4(t.xy * APART, high - r, r);
                whose = ivec3(i, j);
                leaves = vec4(ground.rgb, t.w);
            }
#ifdef TREES        // below its crown one looks at the trunk
            float h = -dot(m.xy, way.xy) / max(dot(way.xy, way.xy), 1e-6);
            if (way.z == 1.0) h = clamp(h, 0.0, high - r);
            vec2 off = m.xy + way.xy * h;
            float up_there = p.z + way.z * h;
            if (h > met.x && h <= top && up_there >= 0.0 && up_there <= high - r && dot(off, off) < 0.0016 * r * r * (2.0 - up_there / max(high - r, 0.1))) {
                met = vec4(h, normalize(vec3(-way.xy, 0.3)));
                crown = vec4(t.xy * APART, high - r, r);
                whose = ivec3(i, 7);
                leaves = vec4(0.075, 0.060, 0.045, t.w);
            }
#endif
        }
    }
}

// How far it is from a place on a bough to the next one of that tree: deep between two of them it is dark.  at: metres east, north and up.
float to_next_bough(vec3 at, vec4 crown, ivec3 whose, float own) {
    float off = 9.0;
    vec2 u = vec2(cos(6.2832 * own), sin(6.2832 * own));
    vec3 any = any_of(uvec3(whose.xy, 0) * EACH);
    at -= crown.xyz;
    for (int j = 0; j < 7; j++) {
        vec4 one = crown.w * bough(any, j, u);
        if (j != whose.z) off = min(off, length(at - one.xyz) - one.w);
    }
    return off;
}

const float TALL = 11.0;    // metres the highest trees have, TREES_HIGH in ps2_video.c

// What grows between the trees of a wood is 0.42 as high as those: a level surface, dark between the crowns.  From close by it would look like a table
// top, so there one sees the floor of the wood, and from 60 to 140 metres away it comes up.  The step in which a line of sight, `way` with each back
// from p, gets to it; -1e9: it does not.  back: how many it is to the camera, low: where it ends; tall: how high the trees are.
float young_at(vec3 p, vec3 way, float back, float low, float tall) {
    float high = 0.42 * tall, wide = length(way.xy), at = way.z > 0.0 ? (high - p.z) / way.z : -1e9;
    if (way.z > 0.0 && (back - at) * wide >= 140.0) return at;
    float over = back;
    if (p.z + way.z * low >= high * smoothstep(60.0, 140.0, (back - low) * wide)) return -1e9;
    for (int k = 0; k < 7; k++) {
        at = 0.5 * (low + over);
        if (p.z + way.z * at < high * smoothstep(60.0, 140.0, (back - at) * wide)) low = at;
        else over = at;
    }
    return over;
}

// How far up its tree a place is, 0 to 1.  Some light gets below the crowns too.
float up_it(float high, float tall) { return mix(0.15, 1.0, smoothstep(0.10 * tall, 0.85 * tall, high)); }

const float LAST = 3.2;     // metres a pixel covers where the last trees are
const float BRIGHT = 1.5;   // measured: it makes woods as bright on average as they are in the game's picture

// How much light leaves send to the camera.  at: metres east, north and above the ground; m: which way the bough faces there; fold: how far it is
// to the next one; high: how far up its tree that is, 0 to 1, or -1 for what grows between the trees; shade: of other trees; own: a number of
// the tree's own; colour: its colour, and then with the light's; pixel: metres it covers; down: how far the line of sight, v, goes down with
// each metre; to: where the sun is; sun: how much of it gets there.
float leaves_lit(vec3 at, vec3 m, float fold, float high, float shade, float own, inout vec3 colour, float pixel, float down, vec3 v, vec3 to, float sun) {
    // bunches of leaves, and leaves, each of which looks its own way: as fine as can be seen, farther away whole twigs
    float fine = 1.0 - smoothstep(0.7, 1.3, pixel);
    float size = max(log2(18.0 * pixel), -1.0), finer = exp2(-floor(size)), s1 = 1.0 - smoothstep(0.35, 0.80, pixel / 0.37), s2 = 0.85 * fine / (1.0 + 0.35 * max(size, 0.0));        // finer ones, or with more contrast, shimmer when the camera moves
    vec4 bunch = vec4(0.5, 0.0, 0.0, 0.0), leaf = bunch.yzwx;
    if (fine > 0.0) {
        bunch = lumps(at.zxy * 2.7 + 40.0);
        at = at.yzx * vec3(6.0, 10.0, 8.0) + 0.8 * bunch.yzw;
        float next = fract(size);
        leaf = leaves_at(at * finer);
        if (next > 0.0) leaf = mix(leaf, leaves_at(0.5 * at * finer), next);
    }
    m = normalize(m - 0.40 * s1 * bunch.zwy);
    // the smaller they are, the less is left of their light and dark sides
    float small = 0.7 * smoothstep(0.6, 2.4, pixel), along = dot(v, to);
    float deep = high < 0.0 ? smoothstep(0.15, 0.60, down) : 1.0;      // looking along the wood it is dark between them
    s2 *= deep;
    float open = high < 0.0 ? 0.65 : mix(high, 0.86, small);
    float gap = mix(1.0, 0.70 + 0.60 * bunch.x, s1) * mix(1.0, mix(1.15, 0.80, smoothstep(0.30, 0.75, leaf.w)), s2) * (high < 0.0 ? 1.0 : 1.0 + 0.28 * bunched - 0.75 * between);
    float lit = (0.35 + 0.65 * open) * (0.35 + 0.65 * smoothstep(-0.35, 0.9, fold)) * gap * (0.80 + 0.40 * own);
    // On the whole a wood is as bright as the game paints it: more so with the sun behind one, less so towards it, and under a grey sky
    // hardly either.  0.64: how much of the sun a crown catches on average
    float sunny = mix((1.0 - 0.85 * shade) * max(0.75 * dot(m, to) + 0.25, 0.0) / 0.64, 1.0 - 0.79 * along, small);
    float direct = 0.75 * sun * dot(sea.l_sunny.rgb, LUMA);
    lit *= BRIGHT * mix(0.75 + 0.42 * m.z, sunny, direct) / (1.0 - 0.32 * direct * along) * exp2((0.9 + 0.5 * bunched) * s2 * dot(leaf.xyz, normalize(to + vec3(0.0, 0.0, 1.0))));
    lit *= 0.35 + 0.65 * deep;
    lit = min(lit, 1.4) + 0.8 * (1.0 - exp(-max(lit - 1.4, 0.0) / 0.8));       // no leaf gets lost in the brightest places
    // where the sun gets there they are yellower, and no two trees are quite the same green
    colour *= 1.0 + (clamp(lit, 0.0, 1.6) - 0.8) * vec3(0.05, 0.02, -0.10) + (fract(5.0 * own) - 0.5) * vec3(0.12, 0.04, -0.05);
    return lit;
}

#ifndef TREES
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

// ---- what the ground is made of ----
// From close by the game's picture of the ground is a blur.  There it gets its colour only, and this is what has that colour.
layout(set = 2, binding = 3) uniform sampler2DArray close_by;   // grass, soil with stones, rock, snow, paving: see close.frag
const float SQUARE = 4.0;                                       // metres on a side of each, as WIDE there
const int GRASS = 0, SOIL = 1, ROCK = 2, SNOW = 3, PAVING = 4, KINDS = 5;
// how high they are, metres; how uneven; and how much darker or brighter it is as far below or above that
const vec3 HIGH[KINDS] = vec3[](vec3(0.064, 0.050, 0.22), vec3(0.002, 0.012, 0.14), vec3(-0.027, 0.049, 0.20), vec3(0.0, 0.012, 0.03), vec3(0.0, 0.006, 0.02));
const mat2 TURNED = mat2(0.6, 0.8, -0.8, 0.6);                  // with these numbers it still comes round after so many metres as l_place

// None of them may be seen again and again: side by side they would look like a woven cloth.  So the ground is laid out in patches some metres wide, every
// second one with its square turned, and each from another corner of it.  far: metres east and north.
struct Laid { vec2 one, other; float turned; };     // from where: that of the straight one and of the turned one; which of the two it is, 0 to 1
Laid laid_out(vec2 far) {
    float at = 10.0 * sea_noise(far / 24.0).x + 3.0 * sea_noise(far / 6.0 + 5.5).x, n = floor(at), over = smoothstep(0.35, 0.65, at - n), odd = mod(n, 2.0);
    const vec2 ON = vec2(0.6180, 0.4142);
    return Laid(fract((n + odd) * ON), fract((n + 1.0 - odd) * ON), odd > 0.5 ? 1.0 - over : over);
}

// A place of one of them.  xy: its slope, z: how bright it is, 1 on the whole, w: how high, metres.
vec4 made_of(int kind, vec2 q, vec2 qx, vec2 qy, Laid laid) {
    vec4 a = vec4(0.0);
    float side = kind == GRASS ? SQUARE / 1.6 : SQUARE;         // a little blurred: blades are finer than a pixel, and would glitter when the camera moves
    if (laid.turned < 0.999) a = textureGrad(close_by, vec3(q / SQUARE + laid.one, kind), qx / side, qy / side);
    if (laid.turned > 0.001) {
        vec4 b = textureGrad(close_by, vec3(TURNED * q / SQUARE + laid.other, kind), TURNED * qx / side, TURNED * qy / side);
        b.xy = (b.xy - 0.5) * TURNED + 0.5;
        a = mix(a, b, laid.turned);
    }
    return vec4(4.0 * a.xy - 2.0, 2.0 * a.z, 0.3 * a.w - 0.1);
}
float high_there(int kind, vec2 q, float level, Laid laid) {
    return 0.3 * textureLod(close_by, laid.turned < 0.5 ? vec3(q / SQUARE + laid.one, kind) : vec3(TURNED * q / SQUARE + laid.other, kind), level).a - 0.1;
}

// The same, but from one patch to the next one height goes over into the other.  For what stands up so far that a step between them would be seen: as a
// thin line, where the ground is smooth and bright.
float high_over(int kind, vec2 q, float level, Laid laid) {
    float h = 0.0;
    if (laid.turned < 0.999) h = (1.0 - laid.turned) * textureLod(close_by, vec3(q / SQUARE + laid.one, kind), level).a;
    if (laid.turned > 0.001) h += laid.turned * textureLod(close_by, vec3(TURNED * q / SQUARE + laid.other, kind), level).a;
    return 0.3 * h - 0.1;
}

// Snow has as much blue as red, or more.  Pale sand and dry ground can be as bright, but are a little yellow.
float snowy(vec3 c) { return 1.0 - smoothstep(0.06, 0.13, (c.r - c.b) / max(max(c.r, max(c.g, c.b)), 0.02)); }

// No ground is as black as the game's picture is in places: from close by it would look like a hole.
vec3 not_black(vec3 c) {
    float y = dot(c, LUMA);
    return c + length(vec2(y, 0.07 * light_here())) - y;
}

// The game's colours go over into each other for metres.  Here it is the one or the other: `which`, around 0.5, is uneven, and where it is low the
// brighter one comes farther.  What is of one colour all around stays as it is.  soft: 0.5, and it is as in the picture.
vec3 one_or_other(vec3 c, float which, float soft) {
    float y = max(dot(c, LUMA), 0.002), lo = y, hi = y;
    vec3 mean = c;
    for (int i = 0; i < 4; i++) {
        vec3 one = dot_of(dots_at + vec2(i < 2 ? 0.8 : -0.8, (i & 1) == 0 ? 0.8 : -0.8)).rgb;
        float b = dot(one, LUMA);
        lo = min(lo, b);
        hi = max(hi, b);
        mean += one;
    }
    which = clamp(which, soft, 1.0 - soft);
    c = mix(0.2 * mean, c, 0.6) + 0.004;
    y = mix(lo, hi, smoothstep(which - soft, which + soft, (y - lo) / max(hi - lo, 1e-3)));
    return not_black(c * y / dot(c, LUMA));
}

float turned_there(float built) { return built - (built >= HOUSED ? HOUSED : 1.0); }
// How much of the ground is built over somewhere: from one tile to the next it takes some 100 metres.  y: how far its streets are turned, as above, or 2.
// p: metres from the camera, east and north.
vec2 built_over(vec2 p) {
    vec2 at = (sea.eye.xy + p) * (4.92 / 2048.0) - 0.5, part = fract(at), f = smoothstep(0.35, 0.65, part);
    ivec2 i = ivec2(floor(at));
    vec4 v;
    for (int k = 0; k < 4; k++) v[k] = built_there(i + ivec2(k & 1, k >> 1));
    float own = v[(part.x > 0.5 ? 1 : 0) + (part.y > 0.5 ? 2 : 0)];
    v = clamp(v, 0.0, 1.0);
    return vec2(mix(mix(v.x, v.y, f.x), mix(v.z, v.w, f.x), f.y) * smoothstep(3000.0, 2700.0, max(abs(p.x), abs(p.y))), max(turned_there(own), 0.0));
}
vec2 way_of(float turned) { return turned < 2.0 ? vec2(cos(1.5708 * turned), sin(1.5708 * turned)) : vec2(1.0, 0.0); }
vec2 street_way(float turned) { return way_of(turned > 0.0 && turned < 2.0 && determinant(dots_per_metre) < 0.0 ? 1.0 - turned : turned); }      // in the picture, which may be mirrored

// The picture as squares with sharp edges, as large as a dot, whose sides run along `way`.  wide: how wide an edge is, in dots.
vec3 square_of(vec2 at, float wide, vec2 way) {
    vec2 beside = vec2(-way.y, way.x), q = vec2(dot(at, way), dot(at, beside)), i = floor(q);
    q = i + clamp((q - i - 0.5) / wide + 0.5, 0.0, 1.0);
    return dot_of(q.x * way + q.y * beside).rgb;
}
// The picture of a town, whose roofs, yards and streets have such edges.  What differs only a little goes over into each other as before, or it would look
// like a quilt.  And the light of a lamp has no edge.  foot: metres a pixel covers, turned: as from built_over.
vec3 blocks(vec2 at, float foot, float turned) {
    vec3 soft = dot_of(at).rgb;
    if (turned >= 2.0) return soft;
    vec3 sharp = square_of(at, clamp(3.0 * foot * length(dots_per_metre[0]), 0.04, 1.0), street_way(turned));
    return mix(soft, sharp, smoothstep(0.10, 0.32, length(sharp - soft) / max(length(sharp + soft), 0.05)));
}
// A town's own picture `finer` times as fine, as `again`, but as squares that run along its streets.
float roofs(vec2 at, float finer, float one, float foot, float turned) {
    float seen = (1.0 - smoothstep(0.3, 0.9, foot * finer / one)) * far_from_edge();
    if (seen <= 0.0) return 0.0;
    vec2 size = dots_within.zw - dots_within.xy, back = 1.0 - 2.0 * fract(0.5 * finer * (at - dots_within.xy) / size), q = dots_within.xy + (1.0 - abs(back)) * size;
    vec3 sum = vec3(0.0);
    for (int i = 0; i < 4; i++) sum += dot_of(q + vec2(i < 2 ? 2.0 : -2.0, (i & 1) == 0 ? 2.0 : -2.0)).rgb;
    float y = dot(square_of(q, clamp(1.5 * foot * finer / one, 0.04, 1.0), street_way(turned) * vec2(back.x < 0.0 ? -1.0 : 1.0, back.y < 0.0 ? -1.0 : 1.0)), LUMA), m = 0.2 * (dot(sum, LUMA) + y);
    return seen * clamp((y - m) / max(m, 0.02), -1.0, 1.0);
}

// How much of the ground of a town is a quay, a runway or a square: what is as bright as concrete there, and green nowhere.
float concrete(vec3 c, float town, float green) { return town * (1.0 - green) * smoothstep(0.28, 0.40, dot(c, LUMA) / light_here()); }

// The ground as it is seen from close by.  c: the game's colour, dots: and what is around there; from: metres from the camera, east, north and up,
// dx, dy: how that changes from pixel to pixel; n: which way the ground faces; pixel, foot: metres a pixel covers, across the line of sight and on the
// ground; green, snow: how much of it is; town: as from built_over; ragged: see `which` above; sun: how much gets there, to: where from.
vec3 near_ground(vec3 c, Dots dots, vec3 from, vec3 dx, vec3 dy, vec3 n, float pixel, float foot, float green, float snow, vec2 town, float ragged, float sun, vec3 to) {
    vec3 at = sea.l_place.xyz + from;
    // on a steep side it is laid on from the side
    float side = smoothstep(0.66, 0.50, n.z), east = smoothstep(-0.05, 0.05, abs(n.x) - abs(n.y));
    bool is_side = side > 0.5;
    vec2 q = is_side ? vec2(east > 0.5 ? at.y : at.x, at.z) : at.xy, qx = is_side ? vec2(east > 0.5 ? dx.y : dx.x, dx.z) : dx.xy, qy = is_side ? vec2(east > 0.5 ? dy.y : dy.x, dy.z) : dy.xy;
    vec2 far = sea.eye.xy + from.xy;        // for what may be less exact, and does not begin anew
    Laid laid = laid_out(is_side ? q : far);
    vec3 wide = folds(is_side ? q : far, 11.0, max(foot, 0.2));
    // what it is made of: how much of each of them
    float w[KINDS];
    float warm = (dots.mean.r - dots.mean.b) / max(max(dots.mean.r, max(dots.mean.g, dots.mean.b)), 0.02), dry = smoothstep(0.10, 0.30, warm);
    float tufts = smoothstep(0.30, 0.70, 0.6 * sea_noise(far / 6.1 + 3.3).x + 0.4 * sea_noise(far / 1.7).x);
    // it is snow where the picture is so bright, whatever the light is
    w[SNOW] = max(snow, smoothstep(0.50, 0.66, max(dot(dots.mean, LUMA), dot(c, LUMA)) / light_here()) * snowy(dots.mean)) * (1.0 - town.x);
    w[ROCK] = smoothstep(0.80, 0.62, n.z) * (1.0 - w[SNOW]);
    w[GRASS] = max(green, 0.90 * dry * tufts * (1.0 - town.x)) * (1.0 - w[ROCK]) * (1.0 - w[SNOW]);
    w[SOIL] = max(1.0 - w[SNOW] - w[ROCK] - w[GRASS], 0.0);
    w[PAVING] = town.x * w[SOIL];
    w[SOIL] -= w[PAVING];
    int first = SOIL;
    for (int k = 0; k < KINDS; k++) if (w[k] > w[first]) first = k;
    // the line of sight comes down through it.  Where another kind is as good there is no depth, so that none is seen to end there; and it begins sooner
    // for what is high, or all blades would stand in one row there, like a curtain
    vec3 v = normalize(from);
    vec2 aside = -v.xy / max(-v.z - dot(n.xy, v.xy) / max(n.z, 0.3), 0.2);
    float top = HIGH[first].x + 2.6 * HIGH[first].y, low = HIGH[first].x - 2.0 * HIGH[first].y;
    float deep = is_side || first == SNOW || first == PAVING ? 0.0 : smoothstep(0.09, 0.05, pixel);
    float level = max(log2(pixel * 1024.0 / SQUARE) + 2.3, 0.0);        // only what is a few pixels wide stands up, or it would glitter
    if (deep > 0.0 && w[first] < 0.98) deep *= smoothstep(0.58, 0.88, w[first] + 0.10 * clamp((high_there(first, q, level, laid) - HIGH[first].x) / HIGH[first].y, -1.5, 0.8));
    if (deep > 0.0) {
        float steps = clamp((top - low) * length(aside) * 1024.0 / SQUARE * exp2(-level) / 1.5, 8.0, 40.0), each = (top - low) / steps, over = top, h = 0.0, was = -1.0;
        for (float i = 1.0; i <= steps; i += 1.0) {
            over = top - each * i;
            h = high_there(first, q + aside * over, level, laid);
            if (h >= over) { over += each * clamp((h - over) / max(h - over + over + each - was, 1e-4), 0.0, 1.0); break; }
            was = h;
        }
        q += deep * aside * over;
    }
    // where two of them meet the higher one covers the other; between blades of grass there is what they grow on, in their shade
    vec4 it = vec4(0.0);
    float up_here = 0.0, hollow = 0.0, grass = 0.0, all = 1e-6;
    for (int k = 0; k < KINDS; k++) if (w[k] > 0.02) {
        vec4 one = made_of(k, q, qx, qy, laid);
        float up = clamp((one.w - HIGH[k].x) / HIGH[k].y, -2.0, 2.0), much = smoothstep(0.02, 0.10, w[k]) * exp2(16.0 * (1.5 * w[k] + (k == GRASS ? 0.50 : 0.30) * up));
        if (k != GRASS) one.z *= 1.0 - 0.28 * w[GRASS];
        else grass = much;
        it += much * one;
        up_here += much * up;
        hollow += much * HIGH[k].z;
        all += much;
    }
    it /= all;
    up_here /= all;
    hollow /= all;
    grass /= all;
    float paved = smoothstep(0.25, 0.60, w[PAVING]);
    if (paved < 1.0) c = one_or_other(c, ragged + 0.10 * up_here, 0.25);
    if (paved > 0.0) {
        float one = 1.0 / max(length(dots_per_metre[0]), 0.01);
        vec3 town_there = blocks(dots_at, foot, town.y);
        if (town.y < 2.0) town_there = not_black(town_there);
        const vec2 LANES[5] = vec2[](vec2(2.3, 0.30), vec2(5.3, 0.28), vec2(13.0, 0.24), vec2(31.0, 0.18), vec2(73.0, 0.12));      // how much finer, how much of it
        // that is of one colour, and no small town is seen on it
        float even = 1.0 - 0.75 * smoothstep(0.20, 0.06, dots.mixed) * concrete(dots.mean, town.x, green);
        for (int k = 0; k < 5; k++) town_there *= 1.0 + even * LANES[k].y * roofs(dots_at + 11.0 * float(k), LANES[k].x, one, foot, town.y);
        c = mix(c, town_there, paved);
    }
    // its light
    vec3 lean = is_side ? (east > 0.5 ? vec3(0.0, it.x, it.y) : vec3(it.x, 0.0, it.y)) : vec3(it.xy, 0.0);
    float faces = dot(n, to), share = sun * dot(sea.l_sunny.rgb, LUMA) / max(dot(sea.l_sunny.rgb + sea.l_shady.rgb, LUMA), 0.01) * smoothstep(-0.05, 0.25, faces);
    lean *= 1.0 - 0.6 * w[SNOW];        // light goes some way through it
    float flat_ = max(faces, 0.45), direct = max(flat_ - dot(lean, to), 0.0) / flat_, shadow = 0.0;
    if (deep > 0.0) {
        vec2 way = to.xy / max(to.z, 0.35);
        float here = high_there(first, q, level, laid);
        for (int i = 1; i <= 5; i++) {
            float more = (top - here) * float(i) / 6.0;
            shadow = max(shadow, high_there(first, q + way * more, level, laid) - here - more);
        }
        shadow = 0.8 * deep * smoothstep(0.0, 0.02, shadow);
    }
    float light = mix(1.0 + hollow * up_here, direct * (1.0 - shadow), share);
    c *= mix(vec3(1.0), mix(vec3(0.97, 1.0, 1.0), vec3(1.05, 1.01, 0.90), clamp(it.z - 0.5, 0.0, 1.0)), grass);      // the tips are yellower
    float uneven = (0.4 + 0.6 * smoothstep(0.02, 0.10, dots.mixed)) * (1.0 - 0.7 * w[SNOW]) * (1.0 - w[PAVING]);      // what is all of one colour is smooth
    return c * it.z * light * (1.0 + uneven * (0.30 * sun * dot(wide.yz, -to.xy) + 0.45 * wide.x));
}

// Farther on one looks almost along the ground, and there the game's dots, metres wide, would be pressed into stripes.  Out in the open that does not
// happen: tufts, bushes and stones stand up.  So the line of sight goes down through these, the same patterns, but much larger, and what it comes
// to has the colour that the picture has below it.  What is dark there grows or lies on the ground, and is higher.  from: metres from the camera, falls:
// how many the line gets nearer to the ground with each, pixel: how many it covers across; green, snow: how much of it is; sun: how much gets there,
// to: where from.  xy: how far from there it meets one of them, metres east and north, z: how much brighter or darker that is.
const float WIDER = 8.0, WIDEST = 32.0;     // how many times as large; the place begins anew after a whole number of each, see l_place
// How dark the picture is `off` metres from here, 0 to 1.  mean: how bright it is on the whole.
float dark_there(vec2 off, float mean) { return smoothstep(0.10, 0.55, 1.0 - dot(dot_of(dots_at + dots_per_metre * off).rgb, LUMA) / mean); }
vec3 rough_ground(vec3 from, vec3 n, Dots dots, float falls, float pixel, float green, float snow, float sun, vec3 to) {
    // they stand out from the ground, whichever way that slopes, and on a steep side the patterns are laid on from the side, as in near_ground
    bool is_side = n.z < 0.58, east = abs(n.x) > abs(n.y);
    vec3 v = normalize(from), back = -(v + falls * n) / falls, p = sea.l_place.xyz + from;
    vec2 q = is_side ? vec2(east ? p.y : p.x, p.z) : p.xy, step_on = is_side ? vec2(east ? back.y : back.x, back.z) : back.xy, far = is_side ? q : sea.eye.xy + from.xy;
    float wide = smoothstep(0.16, 0.32, pixel), size = 0.40 * max(pixel / 0.13, 1.0);       // no lower than some three pixels
    float mean = max(dot(dots.mean, LUMA), 0.01), plain = mix(mix(0.30, 0.55, green), 0.20, snow);      // how high they are where it is not dark
    int kind = n.z < 0.71 ? ROCK : snow > 0.5 ? SNOW : GRASS;
    Laid one = laid_out(far / WIDER), two = laid_out(far / WIDEST);
    // only what is some pixels wide stands up, or it would glitter when the camera moves, and nothing finer than the way from one step to the next
    float level = log2(pixel * 1024.0 / SQUARE) + 1.2, top = 1.55 * size, low = -0.30 * size, each = (top - low) / 28.0, over = top, h = 0.0, was = low, e = 0.0;
    level = max(level, log2(each * length(step_on) * 1024.0 / SQUARE) + 0.3);
    vec2 dark = vec2(dark_there(back.xy * over, mean));     // here and four steps farther: that is less than one of the picture's dots
    for (int i = 0; i < 28; i++) {
        if ((i & 3) == 0) dark = vec2(dark.y, dark_there(back.xy * (over - 4.0 * each), mean));
        over -= each;
        vec2 at = q + step_on * over;
        e = 0.0;
        if (wide < 1.0) e += (1.0 - wide) * high_over(kind, at / WIDER, max(level - log2(WIDER), 0.0), one);
        if (wide > 0.0) e += wide * high_over(kind, at / WIDEST, max(level - log2(WIDEST), 0.0), two);
        e = clamp((e - HIGH[kind].x) / HIGH[kind].y, -1.5, 2.0);
        h = (plain + 1.1 * mix(dark.x, dark.y, 0.25 * float((i & 3) + 1))) * size * (0.4 + 0.5 * e);
        if (h >= over) { over += each * clamp((h - over) / max(h + each - was, 1e-4), 0.0, 1.0); break; }
        was = h;
    }
    vec2 at = q + step_on * over, qx = vec2(2.0 * pixel, 0.0), qy = vec2(0.0, 2.0 * pixel);
    vec4 it = vec4(0.0);
    if (wide < 1.0) it += (1.0 - wide) * made_of(kind, at / WIDER, qx / WIDER, qy / WIDER, one);
    if (wide > 0.0) it += wide * made_of(kind, at / WIDEST, qx / WIDEST, qy / WIDEST, two);
    vec3 lean = is_side ? (east ? vec3(0.0, it.x, it.y) : vec3(it.x, 0.0, it.y)) : vec3(it.xy, 0.0);
    float faces = max(dot(n, to), 0.45), direct = max(faces - 0.7 * dot(lean, to), 0.0) / faces;
    float share = sun * dot(sea.l_sunny.rgb, LUMA) / max(dot(sea.l_sunny.rgb + sea.l_shady.rgb, LUMA), 0.01) * smoothstep(-0.05, 0.25, dot(n, to));
    float bright = mix(1.0, it.z, 0.7) * mix(1.0 + 0.16 * e, direct * (1.0 + 0.08 * e), share);
    return vec3(back.xy * over, mix(bright, 1.0, 0.6 * snow));      // light goes some way through snow
}

// ---- houses ----
// A town is an aerial photograph on the ground, and from a low flight its roofs, gardens and streets were pressed into stripes.  So its houses stand
// up.  Each bright dot of it is a roof (house_of in grow.frag), and any_woods says how high.  The line of sight goes from one dot to the next down to the
// first wall or roof.  They stand in rows along the streets, which each tile has its own of.  None is near a building of the game's own or a target.
const float A_DOT = A_TILE / 64.0;
float house_near = 0.0;         // the house that is seen: how much nearer than the ground behind it, as a part of the way there.  0: there is none
#ifdef TOWN
struct House {
    float up;                   // how high above the ground a line ends at it, metres; 0: it gets down to the ground
    float high, along;          // how high its walls are, and where along one that is
    vec2 wall;                  // which way the wall faces, 0: that is a roof
    vec2 lean;                  // how much the roof falls with each metre east and north
    vec2 middle;                // of that dot, metres from the camera
    float own;                  // a number of its own
};
// Whether a house is still there near the end of the town.  there: where it is in its tile, ends: see below.
bool any_house(float own, vec2 there, vec4 ends) {
    vec4 left = ends + vec4(there, A_TILE - there);
    return fract(57.0 * own) > 0.9 * smoothstep(140.0, 10.0, min(min(left.x, left.y), min(left.z, left.w)));
}
// A line comes down from `top` metres above the ground.  from: where it gets to the ground, metres from the camera; back: how far it is from there for
// each metre that it is higher; most: how high they are there, in parts of their height; over: how high the camera is above the ground.
House house_met(vec2 from, vec2 back, float top, float most, float over) {
    House met = House(0.0, 0.0, 0.0, vec2(0.0), vec2(0.0), vec2(0.0), 0.0);
    if (top < 0.1) return met;
    vec2 first = from + back * top, go = -back * top;           // down to the ground t goes from 0 to 1
    bvec2 still = lessThan(abs(go), vec2(1e-4));
    float t = 0.0;
    int side = -1;              // which side of a dot the line comes in on: 0 from the west or east, 1 from the south or north, as its rows run
    for (int part = 0; part < 3 && t < 0.9999; part++) {
        ivec2 tile = ivec2(floor((sea.eye.xy + first + go * (t + 1e-4)) / A_TILE));
        vec2 corner = vec2(tile) * A_TILE - sea.eye.xy, leaves = mix((corner + A_TILE * vec2(greaterThan(go, vec2(0.0))) - first) / go, vec2(1e9), still);
        float last = clamp(min(leaves.x, leaves.y), t + 1e-4, 1.0), built = abs(built_there(tile));
        if (built >= HOUSED) {
            bool turned = built > HOUSED, apart = built_there(tile) < 0.0;
            // how far the town goes on to the west, south, east and north: towards its end there are fewer of them
            vec4 ends = vec4(built_there(tile - ivec2(1, 0)), built_there(tile - ivec2(0, 1)), built_there(tile + ivec2(1, 0)), built_there(tile + ivec2(0, 1)));
            ends = mix(vec4(1e3), vec4(0.0), lessThan(ends, vec4(HOUSED)));
            vec2 way = way_of(built - HOUSED);
            mat2 to = mat2(way.x, -way.y, way.y, way.x);        // along the streets and across them
            vec2 a = to * (first - corner) / A_DOT, b = to * go / A_DOT, at = a + b * (t + 1e-5);       // in dots
            ivec2 cell = ivec2(floor(at)), one = ivec2(sign(b));
            bvec2 along_it = lessThan(abs(b), vec2(1e-4));
            vec2 each = mix(1.0 / abs(b), vec2(1e9), along_it), next = mix((vec2(cell) + vec2(greaterThan(b, vec2(0.0))) - a) / b, vec2(1e9), along_it);
            float edge = turned ? 0.75 * A_DOT : 0.0;           // the next tile has other rows
            for (int i = 0; i < 48 && t < last; i++) {
                float until = min(min(next.x, next.y), last);
                vec2 middle = vec2(cell) + 0.5, there = (turned ? middle * to : middle) * A_DOT;      // of the dot: in the rows, and in the tile
                bool inside = all(greaterThan(there, vec2(edge))) && all(lessThan(there, vec2(A_TILE - edge)));
                vec4 is = inside ? texelFetch(any_woods, (tile & 15) * 64 + ivec2(there / A_DOT), 0) : vec4(0.0);
                if (is.y > 0.0 && (apart || any_house(is.w, there, ends))) {
                    vec2 off = corner + there;
                    // the nearest are lower than the camera, as trees are
                    float high = HOUSES * is.y * most, room = max(over - 6.0, 0.0) + 0.6 * max(length(off) - 20.0, 0.0);
                    // which way the roof falls from its ridge, if it has one.  Along slanted streets most are flat
                    vec2 ridge = is.z < 0.25 || turned && is.w > 0.35 && !apart ? vec2(0.0) : is.z < 0.75 ? vec2(0.0, 1.0) : vec2(1.0, 0.0);
                    float steep = ridge == vec2(0.0) || high > room ? 0.0 : PITCH * A_DOT * most, tip = high + 0.5 * steep;
                    high = min(high, room);
                    if (tip >= top * (1.0 - until) && !taken(sea.eye.xy + off)) {
                        // how high the line is above the roof: where it comes to that dot, above the ridge, and where it leaves it
                        vec2 q0 = a + b * t - middle, q1 = a + b * until - middle;
                        float s0 = dot(q0, ridge), s1 = dot(q1, ridge), mid = s0 * s1 < 0.0 ? s0 / (s0 - s1) : 1.0;
                        float h0 = top * (1.0 - t), h1 = top * (1.0 - until), peak = high + 0.5 * steep;
                        float g0 = h0 - peak + steep * abs(s0), gm = mix(h0, h1, mid) - peak + steep * abs(mix(s0, s1, mid)), g1 = h1 - peak + steep * abs(s1);
                        bool front = side >= 0 && g0 <= 0.0;
                        float on = front ? 0.0 : gm <= 0.0 ? mid * g0 / max(g0 - gm, 1e-5) : g1 <= 0.0 ? mix(mid, 1.0, gm / max(gm - g1, 1e-5)) : -1.0;
                        if (on >= 0.0) {
                            vec2 q = mix(q0, q1, on);
                            met.up = max(mix(h0, h1, on), 0.01);
                            met.high = high;
                            met.middle = off;
                            met.own = is.w;
                            met.along = A_DOT * (side == 0 ? q.y : q.x);
                            if (front) met.wall = (side == 0 ? vec2(-float(one.x), 0.0) : vec2(0.0, -float(one.y))) * to;
                            else if (steep > 0.0) met.lean = PITCH * most * sign(dot(q, ridge)) * ridge * to;
                            return met;
                        }
                    }
                }
                t = until;
                side = next.x < next.y ? 0 : 1;
                cell[side] += one[side];
                next[side] += each[side];
            }
        }
        t = last;
        side = leaves.x < leaves.y ? 0 : 1;
    }
    return met;
}

// Its wall, with windows.  roof: the colour that the picture has there; pixel: metres it covers; share: how much of the light comes from the sun; facing:
// how much of that the wall gets, in parts of what the ground has.
vec3 house_wall(vec3 roof, House h, float pixel, float share, float facing) {
    vec3 c = mix(vec3(dot(roof, LUMA)), roof, 0.75) * mix(0.62, 0.92, h.own);
    // the ground below has the light of its own slope; an upright wall has more of a low sun, or none, and some that comes back from the streets
    c *= mix(0.80, min(0.48 + 0.8 * facing, 1.5), share);
    // storeys of three metres, and two windows for each dot
    vec2 at = vec2(h.along / (0.5 * A_DOT), (h.high - 0.6 - h.up) / 3.0), in_it = abs(fract(at) - 0.5), soft = clamp(pixel / vec2(0.5 * A_DOT, 3.0), vec2(0.01), vec2(0.5));
    vec2 open = clamp((vec2(0.20, 0.24) - in_it) / soft + 0.5, 0.0, 1.0);
    float seen = 1.0 - smoothstep(0.20, 0.60, pixel), window = at.y < 0.0 ? 0.0 : open.x * open.y, any = sea_hash(ivec2(floor(at)) + ivec2(floor(h.middle + sea.eye.xy)));
    c *= mix(0.87, mix(1.0, 0.24 + 0.40 * any * any, window), seen);
    return c * mix(0.75, 1.0, smoothstep(0.0, 2.0, h.up)) * (1.0 + 0.10 * clamp(1.0 - (h.high - h.up) / 0.5, 0.0, 1.0));
}

// What is seen of a town.  from: where the line of sight gets to the ground, here: where dots_at is, both in metres from the camera; normal: which way
// the ground faces.
struct Seen {
    vec3 colour, off;           // off: how far it is from there to the place that is seen instead: a roof.  Metres east, north and up
    float light;                // how much of the sun's light that has, in parts of what the ground has
    float nearer;               // see house_near
    bool wall;
};
float houses_to = 2.2;          // how many metres a pixel covers where the last ones are; those that stand by themselves are lost among the trees sooner
bool in_town(vec3 from, float pixel) {
    float built = built_there(ivec2(floor((sea.eye.xy + from.xy) / A_TILE)));
    houses_to = built < 0.0 ? 1.1 : 2.2;
    return sea.l_woods.y > 0.0 && pixel < houses_to && max(abs(from.x), abs(from.y)) < sea.l_woods.y && abs(built) >= HOUSED;
}
// How high they are there, in parts of their height: far away they rise from the ground, and there are none on a steep side.
float housed(vec3 from, vec3 normal, float pixel) {
    return sea.l_place.w * smoothstep(houses_to, 0.68 * houses_to, pixel) * smoothstep(0.0, 300.0, sea.l_woods.y - max(abs(from.x), abs(from.y))) * smoothstep(0.70, 0.85, normal.z);
}
Seen town_seen(vec3 from, vec3 here, vec3 normal, float pixel, float sun, vec3 to) {
    vec3 v = normalize(from);
    float falls = -v.z - dot(normal.xy, v.xy) / max(normal.z, 0.3), over = falls * length(from), most = housed(from, normal, pixel);
    float share = sun * dot(sea.l_sunny.rgb, LUMA) / max(dot(sea.l_sunny.rgb + sea.l_shady.rgb, LUMA), 0.01);
    vec2 back = -v.xy / max(falls, 0.06), light = to.xy / max(to.z, 0.35);
    House met = house_met(from.xy, back, min(HOUSES * most, over), most, over);
    vec2 off = back * met.up;
    float facing = dot(met.wall, light), nearer = clamp(met.up / max(over, 0.1), 0.0, 0.98);
    bool shade = most > 0.0 && facing >= 0.0 && house_met(from.xy + off - light * met.up, light, HOUSES * most, most, over).up > met.up + 0.1;     // another one stands in its light
    if (met.wall != vec2(0.0)) return Seen(house_wall(dot_of(dots_at + dots_per_metre * (met.middle - here.xy)).rgb, met, pixel, share, shade ? 0.0 : max(facing, 0.0)), vec3(0.0), 1.0, nearer, true);
    float bright = mix(1.0, shade ? 0.35 : clamp((1.0 + dot(met.lean, light)) / sqrt(1.0 + dot(met.lean, met.lean)), 0.0, 1.5), share * min(1.9 * to.z / (to.z + 0.35), 1.0));
    return Seen(bright * dot_of(dots_at + dots_per_metre * (from.xy + off - here.xy)).rgb, vec3(off, met.up), bright, nearer, false);
}
// Far away an edge is finer than a pixel, and would glitter: there it looks four times, in a town.  That is one of the places in the pixel.
vec3 one_of_four(int k, vec3 dx, vec3 dy) { return (0.25 * float(k) - 0.375) * dy + (0.25 * float(k * 2 % 4 + k / 2) - 0.375) * dx; }
float four_times(float pixel) { return houses_to < 2.0 ? 0.0 : smoothstep(0.12, 0.24, pixel); }
// How much of the water there a house on the quay hides.  dx, dy: how far it is to the next pixels.
float behind_house(vec3 from, vec3 normal, vec3 dx, vec3 dy) {
    float pixel = length(from) * sea.l_lens.x / pc.scale, one = 0.0, all = 0.0;
    if (!in_town(from, pixel)) return 0.0;
    float afar = four_times(pixel);
    for (int k = afar < 1.0 ? -1 : 0; k < (afar > 0.0 ? 4 : 0); k++) {
        vec3 at = k < 0 ? from : from + one_of_four(k, dx, dy), v = normalize(at);
        float falls = -v.z - dot(normal.xy, v.xy) / max(normal.z, 0.3), over = falls * length(at), most = housed(at, normal, pixel);
        if (house_met(at.xy, -v.xy / max(falls, 0.06), min(HOUSES * most, over), most, over).up > 0.0) {
            if (k < 0) one = 1.0;
            else all += 0.25;
        }
    }
    return mix(one, all, afar);
}
#else
float behind_house(vec3 from, vec3 normal, vec3 dx, vec3 dy) { return 0.0; }
#endif

#ifdef TOWN
// The tree that stands on the way from the camera to a house that is seen `up` metres above the ground.  rgb: what is seen of it, a: how much, 0: there is
// none.  on: where that line of sight would get to the ground, here: the place that dots_at is that of; aside: how far it is to there for each metre up.
vec4 tree_before(vec2 on, vec2 here, vec2 aside, float up, float pixel, float down, vec3 v, vec3 to, float sun) {
    vec2 light = to.xy / max(to.z, 0.35), base = on - here;
    float top = TALL * max(gardens(on), gardens(on + aside * TALL));
    if (pixel >= LAST || up >= top || !any_near(base + aside * up, base + aside * 1.05 * top)) return vec4(0.0);
    vec4 met = vec4(up, 0.0, 0.0, 1.0), crown, none, grown = vec4(0.5), nothing;
    ivec3 whose = ivec3(0, 0, -1), nobody;
    bunched = 1.0 - smoothstep(0.05, 0.12, pixel);
    trees_met(vec3(on, 0.0), vec3(aside, 1.0), top, up, here, TALL, ALL, vec2(pixel, 0.0), 0.55, met, crown, whose, grown);
    if (whose.z < 0) return vec4(0.0);
    vec2 there = on + aside * met.x;
    vec4 over = vec4(met.x + 0.3, 0.0, 0.0, 1.0);
    trees_met(vec3(there - light * met.x, 0.0), vec3(light, 1.0), top, over.x, here, TALL, ALL, vec2(0.0), -1.0, over, none, nobody, nothing);
    vec3 tint = grown.rgb * (0.80 + 0.40 * sea_noise(crown.xy / 55.0 + 7.7).x);
    float lit = leaves_lit(leaves_on, met.yzw, to_next_bough(vec3(there, met.x), crown, whose, grown.w), up_it(met.x, TALL * gardens(crown.xy)), smoothstep(0.3, 2.5, over.x - met.x), grown.w, tint, pixel, down, v, to, sun);
    return vec4(tint * clamp(lit, 0.1, 2.2), 1.0 - smoothstep(0.5 * LAST, LAST, pixel));
}
#endif

// Up to there trees.frag draws them, and only their shade is missing.  falls: how much a line of sight comes nearer to the ground with each metre.
bool drawn_apart(vec3 from, float falls) { return length(from) <= (falls < FLAT - 0.002 ? FLAT_TO : OWN); }

// A steep side is drawn out on the game's picture of it, which was taken from above.  So the rock that is seen close by is there once more, twenty times and
// five times as large: crags and gullies.  How bright they are, in parts of what that side is.  at: metres; n: which way it faces.
float crags(vec3 at, vec3 dx, vec3 dy, vec3 n, float sun, vec3 to) {
    bool east = abs(n.x) > abs(n.y);
    vec2 q = east ? at.yz : at.xz, qx = east ? dx.yz : dx.xz, qy = east ? dy.yz : dy.xz, slope = vec2(0.0);
    float b = 1.0;
    for (int k = 0; k < 2; k++) {
        float wide = k == 0 ? 80.0 : 20.0;              // metres: PS2_LIGHT_NEAR, where sea.l_place begins anew, has whole numbers of them
        vec4 one = textureGrad(close_by, vec3(q / wide + 0.37 * float(k), ROCK), qx / wide, qy / wide);     // as in made_of
        slope += (k == 0 ? 1.0 : 0.7) * (4.0 * one.xy - 2.0);
        b *= 1.0 + (k == 0 ? 0.9 : 0.6) * (2.0 * one.z - 1.0);
    }
    vec3 lean = east ? vec3(0.0, slope) : vec3(slope.x, 0.0, slope.y);
    float faces = max(dot(n, to), 0.35), direct = clamp((faces - 0.8 * dot(lean, to)) / faces, 0.15, 1.9);
    float share = sun * dot(sea.l_sunny.rgb, LUMA) / max(dot(sea.l_sunny.rgb + sea.l_shady.rgb, LUMA), 0.01) * smoothstep(-0.05, 0.25, dot(n, to));
    return b * mix(clamp(1.0 + 0.5 * slope.y, 0.5, 1.4), direct, share);
}

// Sand in the sun: its red comes to its end first, and with the others still growing it would turn from sand to the white of bones.  So from some way below
// that on it gets brighter more and more slowly, all three alike, and the warm light does not make it as orange as a peach.  Snow has no such colour, and
// stays as white as it is.
vec3 not_bleached(vec3 c) {
    const float FROM = 0.55, TO = 0.86;
    float most = max(c.r, max(c.g, c.b)), sand = smoothstep(0.06, 0.20, (c.r - c.b) / most);
    if (most <= FROM) return c;
    c = mix(c, vec3(dot(c, LUMA)), 0.28 * sand * smoothstep(FROM, 0.85, most));
    return c * mix(1.0, (FROM + (TO - FROM) * (1.0 - exp((FROM - most) / (TO - FROM)))) / most, sand);
}

// c: the game's colour of the ground; from: metres from the camera, east, north and up; normal: which way it faces; foot: metres a
// pixel covers; dots: what is around there in the game's picture; sun: how much gets there; wet: there is water, and only what stands before it counts.
vec3 close_ground(vec3 c, vec3 from, vec3 normal, float foot, Dots dots, float sun, vec3 dx, vec3 dy, bool wet) {
    float pixel = length(from) * sea.l_lens.x / pc.scale;       // metres it covers across the line of sight
    if (foot > 4.0 && pixel > LAST) return c;
    only_green = bare_there(sea.eye.xy + from.xy);
    if (only_green) dots = dots_about(dots_at, c);
    vec3 to = normalize(sea.shine.xyz + vec3(0.0, 0.0, 1e-3)), v = normalize(from);
    float roof = 1.0, afar = 0.0, falls_there = -v.z - dot(normal.xy, v.xy) / max(normal.z, 0.3), down = max(falls_there, 0.06);
    float up_there = 0.0;               // how high the roof is that is seen,
    vec4 tree_there = vec4(0.0);        // and what of a tree is before it, or before a wall
#ifdef TOWN
    if (in_town(from, pixel)) {
        afar = four_times(pixel);
        vec4 all = vec4(0.0);
        Seen it;
        if (afar < 1.0) it = town_seen(from, from, normal, pixel, sun, to);
        if (afar > 0.0) {
            vec3 first;
            for (int k = 0; k < 4; k++) {       // opposite corners first
                Seen one = town_seen(from + one_of_four(k == 1 ? 3 : k == 3 ? 1 : k, dx, dy), from, normal, pixel, sun, to);
                if (!wet || one.nearer > 0.0) all += vec4(one.colour, 1.0);
                house_near += 0.25 * one.nearer;
                if (afar == 1.0 && k == 0) it = one;
                if (k == 0) first = one.colour;
                else if (k == 1 && all.w == 2.0 && dot(abs(one.colour - first), LUMA) < 0.06 * dot(one.colour + first, LUMA)) {       // one surface: that is enough
                    house_near *= 2.0;
                    break;
                }
            }
        }
        all /= max(all.w, 1.0);
        if (afar < 1.0) house_near = mix(it.nearer, house_near, afar);
        if (wet && (afar == 1.0 || it.nearer == 0.0)) return all.rgb;
        if (it.nearer > 0.0 && !drawn_apart(from, falls_there)) {
            vec2 on = sea.eye.xy + from.xy;
            tree_there = tree_before(on, on, -v.xy / down, it.nearer * falls_there * length(from), pixel, down, v, to, sun);
        }
        if (it.wall) return mix(mix(it.colour, all.rgb, afar), tree_there.rgb, tree_there.a);
        if (it.off.z > 0.0) {
            dots_at += dots_per_metre * it.off.xy;
            place_at += it.off.xy;
            from += it.off;
            up_there = it.off.z;
            c = dot_of(dots_at).rgb;
            dots = dots_about(dots_at, c);
        }
        c = mix(c, all.rgb, afar);
        roof = mix(it.light, 1.0, afar);
    }
#endif
    // down a steep side the pattern runs on, instead of being drawn out
    float steep = smoothstep(0.75, 0.45, normal.z), y = dot(c, LUMA), most = max(max(c.r, max(c.g, c.b)), 0.02);
    vec2 p = sea.eye.xy + from.xy + steep * normalize(normal.xy + 1e-5) * (sea.eye.z + from.z);
    vec3 mean = dots.mean, kind = mix(mean, c, smoothstep(0.03, 0.12, y) * smoothstep(0.15, 0.40, foot));     // a black dot in a wood is a gap in it
    vec4 leaves = dots.leaves;
    // close by a single dot that is not green is no clearing, but a bright one is part of a track
    float close = 1.0 - smoothstep(0.35, 0.90, foot);
    float track = close * (1.0 - leafy(c)) * smoothstep(1.10, 1.35, y / max(dot(mean, LUMA), 0.01));
    float green = max(leafy(kind), close * smoothstep(1.2, 2.4, leaves.a)) * (1.0 - track) * (1.0 - smoothstep(0.40, 0.55, y)) * (1.0 - steep) * (1.0 - dark_brown(c).y);
    float snow = smoothstep(0.42, 0.62, y) * (1.0 - smoothstep(0.12, 0.30, 1.0 - min(c.r, min(c.g, c.b)) / most)) * snowy(c) * snowy(mean);      // a single grey dot on a plain is none
    vec2 town = built_over(from.xy) * vec2(1.0 - steep, 1.0);
    snow = max(snow, smoothstep(0.10, 0.25, (c.b - c.r) / most) * (sea.shine.w > 2.5 ? 0.0 : 1.0)) * (1.0 - steep) * (1.0 - town.x);        // or it is blue: in the shade, or by night
    vec3 f = folds(p, 11.0, foot);
    float bare = 1.0 + (1.0 - 0.25 * smoothstep(0.30, 0.55, y)) * (0.30 * sun * dot(f.yz, -to.xy) + 0.45 * f.x);
    if (snow > 0.0) {       // drifts, and here and there ripples across the wind
        vec3 wide = folds(p + 400.0, 38.0, max(foot, 3.0));
        vec3 fine = folds(vec2(0.32 * p.x + 0.24 * p.y, 0.8 * p.y - 0.6 * p.x) + 2.0 * f.x, 3.6, max(foot, 0.12));
        float gust = smoothstep(0.45, 0.80, sea_noise(p / 90.0).x);
        bare = mix(bare, 1.0 + sun * dot(0.04 * wide.yz + 0.025 * f.yz + 0.04 * gust * fine.yz, -to.xy), snow);
    }
    // roofs and streets: level, not green, and hardly two dots alike.  No folds and stones there, only what is left of them close by.  But a town looks
    // much the same on a smaller scale: its own picture has the lanes and roofs that it is too coarse for
    float built = smoothstep(0.12, 0.28, dots.mixed) * smoothstep(0.90, 0.97, normal.z) * (1.0 - green) * (1.0 - snow);
    float hard = concrete(mean, town.x, green);
    bare = mix(bare, 1.0 + 0.16 * folds(p + 200.0, 1.3, max(foot, 0.05)).x, max(built, hard));
    if (built > 0.0) {
        float one = 1.0 / max(length(dots_per_metre[0]), 0.01);
        bare *= 1.0 + built * (1.0 - 0.75 * hard) * (0.45 * again(dots_at, 2.3, one, foot) + 0.42 * again(dots_at + 11.0, 5.3, one, foot) + 0.28 * again(dots_at + 23.0, 17.0, one, foot));
    }
    float crag = sea.l_place.w * smoothstep(0.70, 0.52, normal.z) * (1.0 - smoothstep(0.8, 3.0, pixel));
    if (crag > 0.0) bare *= mix(1.0, crags(sea.l_place.xyz + from, dx, dy, normal, sun, to), crag);
    float fine = sea.l_place.w * (1.0 - smoothstep(0.05, 0.12, pixel)), edges = (1.0 - fine) * (1.0 - smoothstep(0.15, 0.50, pixel)) * (1.0 - snow);
    // what stands up there, unless it is a town or a track
    float falls = max(-dot(normalize(from), normal), 0.04);
    float stand = sea.l_place.w * smoothstep(0.40, 0.25, falls) * smoothstep(0.015, 0.035, pixel) * (1.0 - smoothstep(0.45, 0.90, pixel)) * (1.0 - town.x) * (1.0 - track);
    vec2 dot0 = dots_at, place0 = place_at;
    vec3 met_there = vec3(0.0, 0.0, 1.0);
    if (stand > 0.0) {
        // nor is all that is blue snow: the ground of mission 1 is as green as it is blue
        met_there = rough_ground(from, normal, dots, falls, pixel, green, snow * max(smoothstep(0.42, 0.62, y), smoothstep(0.02, 0.07, (c.b - c.g) / most)), sun, to);
        dots_at += stand * (dots_per_metre * met_there.xy);
        place_at += stand * met_there.xy;
        c = dot_of(dots_at).rgb;
    }
    float ragged = 0.5;
    if (fine + edges > 0.0 && sea.l_place.w > 0.0) {        // along the ground a pixel is far longer than wide: this keeps what is fine across
        vec2 down_it = steep * normalize(normal.xy + 1e-5), q = (sea.l_place.xy + from.xy + down_it * (sea.l_place.z + from.z)) / 32.0;
        float high = textureGrad(close_by, vec3(q, ROCK), (dx.xy + down_it * dx.z) / 32.0, (dy.xy + down_it * dy.z) / 32.0).a;
        ragged += (1.0 - max(track, town.x)) * 0.16 * (0.3 * high - 0.1 - HIGH[ROCK].x) / HIGH[ROCK].y;        // a track has clean edges, and so has a town
    }
    if (edges > 0.0 && town.x < 1.0) c = mix(c, one_or_other(c, ragged, mix(0.25, 0.45, smoothstep(0.05, 0.20, pixel))), edges * (1.0 - town.x));
    if (edges > 0.0 && town.x > 0.0) c = mix(c, blocks(dots_at, foot, town.y), edges * town.x * (1.0 - afar));
    if (fine > 0.0) {
        c = mix(c, near_ground(c, dots, from, dx, dy, normal, pixel, foot, green, snow, town, ragged, sun, to), fine);
        bare = mix(bare, 1.0, fine);
    }
    if (stand > 0.0) {
        c *= mix(1.0, met_there.z, stand);
        dots_at = dot0;
        place_at = place0;
    }
    float much = bare, seen = green * (1.0 - smoothstep(0.6, 2.0, foot)) * (1.0 - fine), leafs = 0.0, lit = 0.0;
    // dense enough for something to grow between the trees
    float wood = smoothstep(0.5, 0.9, max(leafy(mean), smoothstep(2.4, 4.0, leaves.a))) * green * (1.0 - smoothstep(0.21, 0.28, mix(y, dot(mean, LUMA), close) / light_here()));
    vec3 tint = c;
    float shaded = 1.0;
    // they stand on the ground: what is seen is the first one on the way down to it.  They end where a tree has only a few pixels.  Along a
    // slope that is hardly seen from the side the way down is as good as endless: there they are lower than they should be
    const float tall = TALL;
    sparse = 1.0 - too_steep(normal.z);
    float near = sparse > 0.0 ? 1.0 - smoothstep(0.5 * LAST, LAST, pixel) : 0.0;
    vec2 aside = -v.xy / down, light = to.xy / max(to.z, 0.35);
    float low = max(young_at(vec3(p, 0.0), vec3(aside, 1.0), length(from) * down, 0.0, tall), 0.0);
    vec2 here = sea.eye.xy + from.xy, on = here - aside * up_there;         // p runs on down a steep side: with that the same tree would be there at one height, and gone at the next
    // asked for where the line of sight is as high as what grows between the trees: there trees.frag stops drawing that
    float clear = wood > 0.0 ? cleared(on + aside * low) : 0.0, top = tall;
#ifdef TOWN
    top *= max(gardens(on), gardens(on + aside * tall));
#endif
    wood *= (1.0 - clear) * (1.0 - 0.8 * town.x);
    bool near_by = drawn_apart(from, falls_there);
#ifdef TOWN
    if (up_there > 0.0) {       // on a roof there is only the shade of those beside it
        wood = 0.0;
        near_by = true;
    }
#endif
    if (near > 0.0 && wood < 0.5 && leaves.a <= 0.0) {      // is there anything green on the way to the camera, or to the sun?
        bool some = any_near(vec2(0.0), light * 1.1 * top) || !near_by && any_near(vec2(0.0), aside * 1.05 * top);
        if (some) {         // a tree may be as small as a dot
            float any = 0.0, each = top / clamp(ceil(length(aside) * top / 6.0), 4.0, 26.0);
            for (float h = 0.25 * top; h < 1.1 * top; h += 0.25 * top) any += green_there(light * h);
            for (float h = each; h < 1.05 * top; h += each) any += green_there(aside * h);
            some = any > 0.04;
        }
        if (!some) near = 0.0;
    }
    if (near > 0.0) {
        vec4 met = vec4(max(low * smoothstep(0.3, 0.7, wood), up_there), 0.0, 0.0, 1.0), over = met, crown, none, grown = vec4(c, 0.5), nothing;
        ivec3 whose = ivec3(0, 0, -1), nobody;
        float fold;
        bunched = 1.0 - smoothstep(0.05, 0.12, pixel);
        if (!near_by) trees_met(vec3(on, 0.0), vec3(aside, 1.0), top, met.x, here, tall, ALL, vec2(pixel, 0.0), 0.55, met, crown, whose, grown);
        vec2 there = on + aside * met.x;
        bool grass = whose.z < 0 && wood <= 0.0;
        over.x = met.x + 0.3;
        if (whose.z >= 0 || wood > 0.0) leafs = near * (whose.z < 0 ? wood * (1.0 - fine * smoothstep(2.1, 0.8, low)) : 1.0);      // what is hardly there any more is grass
        bool soft = whose.z < 0 && (wood < 1.0 && (grass || clear > 0.0) || leafs < 0.99 * near * wood);
        trees_met(vec3(there - light * met.x, 0.0), vec3(light, 1.0), top, over.x, here, tall, ALL, vec2(0.0), soft ? -2.0 : -1.0, over, none, nobody, nothing);
        float shade = soft ? over.y : smoothstep(0.3, 2.5, over.x - met.x);
        if (leafs > 0.0) {
            vec3 at = vec3(there, met.x), m = met.yzw;
            if (whose.z < 0) {      // between them lower ones
                vec4 young = trees(there + 31.0, 4.0, 0.95 * wood, pixel);
                m = normalize(vec3(young.yz, 0.35 + sqrt(max(1.0 - dot(young.yz, young.yz), 0.0))));
                grown = vec4(mix(mean, leaves.rgb / max(leaves.a, 0.01), smoothstep(0.5, 1.5, leaves.a)), young.w);
                fold = 1.5 * young.x - 0.25;
                shade = max(shade, 0.3);
            } else {
                fold = to_next_bough(at, crown, whose, grown.w);
                grown.rgb *= 0.80 + 0.40 * sea_noise(crown.xy / 55.0 + 7.7).x;      // here the one kind of tree, there the other
            }
            tint = grown.rgb;
#ifdef TOWN
            float it_has = whose.z < 0 ? tall : tall * gardens(crown.xy);
#else
            const float it_has = tall;
#endif
            lit = leaves_lit(whose.z < 0 ? at : leaves_on, m, fold, whose.z < 0 ? -1.0 : up_it(met.x, it_has), shade, grown.w, tint, pixel, down, v, to, sun);
        }
        if (soft) shaded = 1.0 - 0.45 * min(1.9 * to.z / (to.z + 0.35), 1.0) * near * sun * over.y;    // their shadow on the meadow beside them: when the sun is low most light comes from the sky
    }
    // right before the camera and very far away they are painted, and so are the bushes of a meadow
    if (seen > 0.0 && leafs < 1.0) {
        vec2 bent = p + 1.1 * f.yz + 1.5 * f.x;     // no crown is round
        float grows = clear > 0.0 ? 0.0 : wood;
        vec4 tree = trees(bent, APART, 0.95 * grows, foot), bush = trees(bent + 31.0, 4.0, 0.10 * green + 0.65 * grows, foot);
        bush.x *= 0.45;
        vec4 plan = mix(tree, bush, smoothstep(-0.05 - 0.2 * foot, 0.05 + 0.2 * foot, bush.x - tree.x));
        vec3 n = normalize(vec3(plan.yz + 0.35 * f.yz, 0.35 + sqrt(max(1.0 - dot(plan.yz, plan.yz), 0.0))));
        float crown = (0.42 + 1.25 * sun * max(dot(n, to), 0.0)) * (0.75 + 0.5 * plan.w) * (1.0 + 0.7 * f.x), under = mix(bare, 0.40 + 0.3 * f.x, wood);
        much = mix(much, mix(under, crown, smoothstep(0.0, 0.25 + 0.3 * foot, plan.x)), seen);
        // the game's picture of a wood has its own lights and gaps, which are not where these trees are
        c = mix(c, mean, 0.85 * seen * wood * (1.0 - smoothstep(0.35, 1.5, foot)));
    }
    much = mix(much * shaded, lit, leafs);
    c = mix(c, tint, leafs);
    return mix(c * mix(roof, 1.0, leafs) * mix(1.0, clamp(much, 0.1, 2.2), max(1.0 - smoothstep(2.0, 4.0, foot), leafs)), tree_there.rgb, tree_there.a);
}
#endif
#endif
