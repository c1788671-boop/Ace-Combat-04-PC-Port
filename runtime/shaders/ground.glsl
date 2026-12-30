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
// far browner than any wood: the river in the canyon of mission 10.  x: how much of a wood of that kind it is, y: how much of that river
vec2 dark_brown(vec3 c) {
    float brown = (c.r - c.b) / max(max(c.r, max(c.g, c.b)), 0.02), river = smoothstep(0.42, 0.50, brown);
    return sea.shine.w * (1.0 - smoothstep(0.19, 0.25, dot(c, LUMA) / light_here())) * vec2(smoothstep(0.02, 0.10, brown) * (1.0 - river), river);
}
float leafy(vec3 c) { return max(smoothstep(0.065, 0.10, greenness(c)), dark_brown(c).x); }

vec2 dots_at = vec2(0.0);               // where in its picture this place of the ground is looked up,
mat2 dots_per_metre = mat2(0.0);        // and how far away from that a metre to the east and one to the north are
bool dots_open = false;                 // the picture says itself where there is water
vec4 dots_within = vec4(0.0);           // the first dots and the last of this tile: a picture has 8 x 8 of them side by side, and those beside it lie elsewhere
vec2 dots_all = vec2(1.0);              // how many dots the whole picture has.  One from a texture pack is finer, and may be of this tile alone:
float dots_level = 0.0;                 // on this level of it a dot is as large as the game's
float bunched = 0.0;                    // 1 where trees are so near that their bunches of leaves are seen
float between = 0.0;                    // how deep between those the place is that trees_met has found,
vec3 leaves_on = vec3(0.0);             // and where that is without them: from one leaf to the next they go up and down too steeply, and would show as rings
const float OWN = 500.0;                // metres: closer by trees.frag draws all of them, each triangle those of its own
#ifdef TREES
vec3 in_at = vec3(0.0);                 // the same for how far it is into its triangle from each side: 1 in the corner across, below 0 outside,
mat2x3 in_per_metre = mat2x3(0.0);
vec3 in_least = vec3(-1e9);             // and up to where the trees there count

// How many metres a line of sight, v, has been above ground that counts when it gets to it.
float over_it(vec3 v) {
    vec3 back = in_per_metre * v.xy, room = mix(vec3(1e4), max(in_at - in_least, 0.0) / max(back, 1e-6), greaterThan(back, vec3(1e-6)));
    return min(room.x, min(room.y, room.z));
}
#endif

// How much of a tile's place is water, by how much of it covers what is below.
float open_water(float a) { return 1.0 - smoothstep(0.55, 0.92, a); }

vec4 dot_of(vec2 at) {
    return textureLod(tex, (clamp(at, dots_within.xy, dots_within.zw) + 0.5) / dots_all, dots_level) * v_color;
}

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

// The tile's picture `finer` times as fine: how much brighter or darker that is than what is around it, in parts of that.  It is mirrored where the
// tile ends, so there is no seam.  one: metres from one of its dots to the next, foot: metres a pixel covers.
float again(vec2 at, float finer, float one, float foot) {
    float seen = 1.0 - smoothstep(0.3, 0.9, foot * finer / one);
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
    green *= min(m, mix(0.24 * light, max(m, 0.24 * light), wood)) / max(dot(green, LUMA), 0.01);
    float dry = dots_open ? 1.0 - open_water(here.a) : 1.0, sure = smoothstep(0.25, 0.65, max(leafy(d.mean), smoothstep(1.2, 2.4, d.leaves.a)));
    return vec4(green, sure * max(wood, own) * (1.0 - track) * dry * (1.0 - dark_brown(c).y));
}

#ifndef GROW
// The same `off` metres from here, as grow.frag has found it.
vec4 grown_there(vec2 off) { return textureLod(grown, (clamp(dots_at + dots_per_metre * off, dots_within.xy, dots_within.zw) + 0.5) / vec2(textureSize(grown, 0)), 0.0); }
vec4 growth(vec2 off) {
#ifdef TREES
    if (any(lessThan(in_at + in_per_metre * off, in_least))) return vec4(0.0);     // the ground goes on in another way
#endif
    vec4 c = grown_there(off);
    return vec4(c.rgb * c.rgb * light_here(), c.a);
}

// The bough j of a tree, in parts of how far its crown reaches.  xyz: where its middle is, from that of the crown, w: how far it reaches.
// any: numbers of the tree's own; u: the way it goes out, turned to that of the next one.
vec4 bough(vec3 any, int j, inout vec2 u) {
    if (j == 0) return vec4(0.48 * any.xy - 0.24, 0.36 + 0.08 * any.z, 0.54);
    u = vec2(0.5 * u.x - 0.866 * u.y, 0.5 * u.y + 0.866 * u.x);
    vec3 x = fract(any * (3.7 + 5.3 * float(j)));
    return vec4((0.42 + 0.10 * x.x) * u, 0.40 * x.y - 0.26, 0.44 + 0.10 * x.z);
}

// The same trees standing on the ground, each crown made of seven boughs.  A line goes up from p, `aside` for each metre: the highest place
// between top and low where it touches one of them.  here: the place that dots_at is that of; tall: how high the highest trees are; rough: how
// uneven the boughs, -1: only how high it is there, -2: in y how much of the light on that line they all take.  met: that place, if it is higher
// than what was met before.  x: how high, yzw: which way it
// faces there; crown: where the middle of that one is, and how far it reaches; whose: the square of the tree, and its bough; leaves: their
// colour, and a number of the tree's own.
void trees_met(vec2 p, vec2 aside, float top, float low, vec2 here, float tall, float rough, inout vec4 met, inout vec4 crown, inout ivec3 whose,
               inout vec4 leaves) {
    vec3 way = vec3(aside, 1.0);
    vec2 q = p / APART, up = aside / APART;
    bool x = abs(up.x) > abs(up.y);         // it goes from square to square along this axis, down from the top
    vec2 along = x ? vec2(q.x, up.x) : vec2(q.y, up.y), across = x ? vec2(q.y, up.y) : vec2(q.x, up.x);
    float a = dot(way, way), turned = along.y < 0.0 ? -1.0 : 1.0, start = turned * along.x, each = max(abs(along.y), 1e-3);
    float within = rough < 0.0 ? 0.75 : 1.3;        // the square of how far a crown can reach, in parts of r
    int c = int(floor(start + each * top + REACH)), last = max(int(floor(start + each * low - REACH)), c - 24);
    for (; c >= last; c--) {
        // the trees of these squares are touched only from REACH before them to REACH behind
        float h1 = min((float(c) + 1.0 + REACH - start) / each, top), h0 = max((float(c) - REACH - start) / each, low);
        if (h1 <= met.x) break;
        float y1 = across.x + across.y * h1, y0 = across.x + across.y * h0;
        int n = turned > 0.0 ? c : -c - 1;
        for (int k = int(floor(min(y0, y1) - REACH)); k <= int(floor(max(y0, y1) + REACH)); k++) {
            ivec2 i = x ? ivec2(n, k) : ivec2(k, n);
            vec4 t = tree_of(i, 1.0);
            float high = tall * (0.60 + 0.40 * fract(7.0 * t.w)), r = min(t.z * APART, 0.83 * high);        // a low one is a bush, and not a disc on the ground
            vec3 m = vec3(p - t.xy * APART, r - high);
            float b = dot(m, way), d = b * b - a * (dot(m, m) - within * r * r);
            if (d <= 0.0 || sqrt(d) - b <= a * met.x || felled(t)) continue;
            // whether it is there at all is up to the ground it stands on.  At the edge of a wood they are smaller
            vec4 ground = growth(t.xy * APART - here);
            float grown = smoothstep(0.0, 0.3, 1.25 * ground.w - fract(13.0 * t.w));
            if (grown < 0.1) continue;
            r *= 0.5 + 0.5 * grown;
            high *= 0.5 + 0.5 * grown;
            m.z = r - high;
            if (rough < 0.0) {      // for a shadow a ball will do
                b = dot(m, way);
                d = b * b - a * (dot(m, m) - 0.75 * r * r);
                if (rough > -1.5) {
                    if (d > 0.0) met.x = max(met.x, (sqrt(d) - b) / a);
                } else {            // light falls through its edge, which is as uneven as the crown is
                    vec2 on = p - aside * dot(p, aside) / (1.0 + a);
                    d = clamp(d / (0.75 * a * r * r), 0.0, 1.0);
                    met.y = 1.0 - (1.0 - met.y) * (1.0 - smoothstep(0.0, 0.6, d + min(3.0 * d, 1.0) * (1.1 * sea_noise(on * 0.9).x + 0.5 * sea_noise(on * 2.3).x - 0.8)));
                }
                continue;
            }
            vec2 u = vec2(cos(6.2832 * t.w), sin(6.2832 * t.w));
            vec3 any = any_of(uvec3(i, 0) * EACH);
            for (int j = 0; j < 7; j++) {
                vec4 one = bough(any, j, u);
                vec3 o = m - r * one.xyz;
                float ball = r * one.w, e = dot(o, way), s = dot(o, o), most = ball * (1.0 + 0.5 * rough);
                d = e * e - a * (s - most * most);
                if (d <= 0.0 || sqrt(d) - e <= a * met.x) continue;
                vec4 lump = vec4(0.5, 0.0, 0.0, 0.0);
                if (rough > 0.0) {      // seen from the side the edge is torn, by bunches of leaves with air between them
                    float mid = -e / a, edge = 1.0 - d / (a * most * most), h = (sqrt(d) - e) / a;
                    if (edge > 1.0 - 0.9 * rough) {
                        vec3 bit = vec3(p + aside * mid, mid) * (bunched > 0.5 ? 9.0 : 3.1);
                        if (bunched > 0.5) bit += 0.45 * sin(1.7 * bit.yzx) + 0.35 * sin(2.9 * bit.zxy + 1.0);        // close by it ends in single leaves, which do not stand in rows
                        vec3 c = floor(bit), any = any_of(uvec3(ivec3(c)) * EACH);
                        float gone = bunched > 0.5 ? max(0.7 * any.x, smoothstep(0.25, 0.60, length(bit - c - 0.5 - 0.4 * (any - 0.5)))) : any.x;
                        if (edge > 1.0 - 0.9 * rough * gone) continue;
                    }
                    vec3 on = mix(vec3(p + aside * h, h), vec3(p + aside * mid, mid), smoothstep(0.5, 1.0, edge));
                    lump = lumps(on * 1.3);
                    float deep = 0.0;
                    if (bunched > 0.0) {
                        vec4 one = bunches(on * 1.7);
                        deep = bunched * (1.0 - one.x);
                        lump = mix(lump, vec4(0.8 * lump.x + 0.40 * one.x - 0.1, 0.8 * lump.yzw - 1.1 * one.yzw), bunched);
                    }
                    ball *= 1.0 + rough * (lump.x - 0.5);
                    d = e * e - a * (s - ball * ball);
                    if (d <= 0.0 || sqrt(d) - e <= a * met.x) continue;
                    between = deep;
                    leaves_on = on;
                }
                met.x = (sqrt(d) - e) / a;
                if (rough <= 0.0) leaves_on = vec3(p + aside * met.x, met.x);
                met.yzw = normalize((o + way * met.x) / ball - 0.9 * rough * lump.yzw);
                crown = vec4(t.xy * APART, high - r, r);
                whose = ivec3(i, j);
                leaves = vec4(ground.rgb, t.w);
            }
#ifdef TREES        // below its crown one looks at the trunk
            float h = clamp(-dot(m.xy, aside) / max(dot(aside, aside), 1e-6), 0.0, high - r);
            vec2 off = m.xy + aside * h;
            if (h > met.x && dot(off, off) < 0.0016 * r * r * (2.0 - h / max(high - r, 0.1))) {
                met = vec4(h, normalize(vec3(-aside, 0.3)));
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

// How high the highest trees are.  above: how many metres the camera is above the ground they stand on.  It never gets into one.
float tallest(float above) { return 11.0 * smoothstep(4.0, 16.0, above); }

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
        leaf = mix(leaves_at(at * finer), leaves_at(0.5 * at * finer), fract(size));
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

// c: the game's colour of the ground; from: metres from the camera, east, north and up; normal: which way it faces; foot: metres a
// pixel covers; dots: what is around there in the game's picture; sun: how much gets there.
vec3 close_ground(vec3 c, vec3 from, vec3 normal, float foot, Dots dots, float sun) {
    float pixel = length(from) * sea.l_lens.x / pc.scale;       // metres it covers across the line of sight
    if (foot > 4.0 && pixel > LAST) return c;
    // down a steep side the pattern runs on, instead of being drawn out
    float steep = smoothstep(0.75, 0.45, normal.z), y = dot(c, LUMA), most = max(max(c.r, max(c.g, c.b)), 0.02);
    vec2 p = sea.eye.xy + from.xy + steep * normalize(normal.xy + 1e-5) * (sea.eye.z + from.z);
    vec3 mean = dots.mean, kind = mix(mean, c, smoothstep(0.03, 0.12, y) * smoothstep(0.15, 0.40, foot));     // a black dot in a wood is a gap in it
    vec4 leaves = dots.leaves;
    // close by a single dot that is not green is no clearing, but a bright one is part of a track
    float close = 1.0 - smoothstep(0.35, 0.90, foot);
    float track = close * (1.0 - leafy(c)) * smoothstep(1.10, 1.35, y / max(dot(mean, LUMA), 0.01));
    float green = max(leafy(kind), close * smoothstep(1.2, 2.4, leaves.a)) * (1.0 - track) * (1.0 - smoothstep(0.40, 0.55, y)) * (1.0 - steep) * (1.0 - dark_brown(c).y);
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
    // roofs and streets: level, not green, and hardly two dots alike.  No folds and stones there, only what is left of them close by.  But a town looks
    // much the same on a smaller scale: its own picture has the lanes and roofs that it is too coarse for
    float built = smoothstep(0.12, 0.28, dots.mixed) * smoothstep(0.90, 0.97, normal.z) * (1.0 - green) * (1.0 - snow);
    bare = mix(bare, 1.0 + 0.16 * folds(p + 200.0, 1.3, max(foot, 0.05)).x, built);
    if (built > 0.0) {
        float one = 1.0 / max(length(dots_per_metre[0]), 0.01);
        bare *= 1.0 + built * (0.45 * again(dots_at, 2.3, one, foot) + 0.42 * again(dots_at + 11.0, 5.3, one, foot) + 0.28 * again(dots_at + 23.0, 17.0, one, foot));
    }
    float much = bare, seen = green * (1.0 - smoothstep(0.6, 2.0, foot)), leafs = 0.0, lit = 0.0;
    // dense enough for something to grow between the trees
    float wood = smoothstep(0.5, 0.9, max(leafy(mean), smoothstep(2.4, 4.0, leaves.a))) * green * (1.0 - smoothstep(0.21, 0.28, mix(y, dot(mean, LUMA), close) / light_here()));
    vec3 tint = c;
    float shaded = 1.0;
    // they stand on the ground: what is seen is the first one on the way down to it.  They end where a tree has only a few pixels.  Along a
    // slope that is hardly seen from the side the way down is as good as endless: there they are lower than they should be
    vec3 v = normalize(from);
    float down = max(-v.z - dot(normal.xy, v.xy) / max(normal.z, 0.3), 0.06);
    float tall = tallest(length(from) * down);
    float near = tall > 0.1 ? (1.0 - smoothstep(0.5 * LAST, LAST, pixel)) * (1.0 - steep) : 0.0;
    vec2 aside = -v.xy / down, light = to.xy / max(to.z, 0.35);
    // asked for where the line of sight is as high as what grows between the trees: there trees.frag stops drawing that
    float clear = wood > 0.0 ? cleared(p + aside * 0.42 * tall) : 0.0;
    wood *= 1.0 - clear;
    if (near > 0.0 && wood < 0.5) {     // is there anything green on the way to the camera, or to the sun?
        float any = leaves.a;
        for (float h = 0.25 * tall; h < 1.1 * tall; h += 0.25 * tall) any += leafy(dot_of(dots_at + dots_per_metre * aside * h).rgb) + leafy(dot_of(dots_at + dots_per_metre * light * h).rgb);
        if (any <= 0.0) near = 0.0;
    }
    if (near > 0.0) {
        vec4 met = vec4(0.42 * tall * smoothstep(0.3, 0.7, wood), 0.0, 0.0, 1.0), over = met, crown, none, grown = vec4(c, 0.5), nothing;
        ivec3 whose = ivec3(0, 0, -1), nobody;
        float rough = 0.55 * (1.0 - smoothstep(0.35, 0.80, pixel)), fold;
        bunched = 1.0 - smoothstep(0.05, 0.12, pixel);
        if (length(from) > OWN) trees_met(p, aside, tall, met.x, p, tall, rough, met, crown, whose, grown);     // closer by they are there already
        vec2 there = p + aside * met.x;
        bool grass = whose.z < 0 && wood <= 0.0;
        over.x = met.x + 0.3;
        bool soft = whose.z < 0 && wood < 1.0 && (grass || clear > 0.0);
        trees_met(there - light * met.x, light, tall, over.x, p, tall, soft ? -2.0 : -1.0, over, none, nobody, nothing);
        float shade = soft ? over.y : smoothstep(0.3, 2.5, over.x - met.x);
        if (!grass) {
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
            leafs = near * (whose.z < 0 ? wood : 1.0);
            tint = grown.rgb;
            lit = leaves_lit(whose.z < 0 ? at : leaves_on, m, fold, whose.z < 0 ? -1.0 : up_it(met.x, tall), shade, grown.w, tint, pixel, down, v, to, sun);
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
    return c * mix(1.0, clamp(much, 0.1, 2.2), max(1.0 - smoothstep(2.0, 4.0, foot), leafs));
}
#endif
#endif
