// How dense a cloud is, shared by cloud.frag and cloud_way.frag.  Needs sampler3D noise: r: billows, gba: finer and finer cells.
#include "cloud.glsl"

const float FULL_WIDE = 0.66, FULL_HIGH = 0.56;         // the card's picture leaves its corners empty

vec2 radius_of(int i) { return cloud.size[i].xy * vec2(FULL_WIDE, FULL_HIGH); }

float wisps = 0.5;      // the finest billows at the last place looked at closely

// How dense the cloud is, 0 to 1.  p: from its middle.
float density(vec3 p, int i, vec2 r, float fine) {
    vec3 q = vec3(p.xy / r.x, p.z / r.y);
    if (q.z < 0.0) q.z *= 1.5;                          // flatter underneath
    float inside = 1.0 - dot(q, q);
    if (inside <= 0.0) return 0.0;
    float seed = cloud.place[i].w;
    vec3 at = p / (1.9 * r.x) + vec3(seed, seed * 7.13, seed * 3.71) + vec3(0.0, 0.0, -0.0015 * cloud.down.w);
    float d = textureLod(noise, at, 0.0).r - mix(0.70, 0.12, sqrt(inside)) + 0.10 * (1.0 - fine);
    if (d <= 0.0) return 0.0;
    if (fine > 0.0) {
        vec3 c = textureLod(noise, at * 3.1 + 0.31, 0.0).gba, e = textureLod(noise, at * 9.7 + 0.77, 0.0).gba;
        wisps = 0.65 * dot(c, vec3(0.5, 0.3, 0.2)) + 0.35 * dot(e, vec3(0.4, 0.35, 0.25));
        d -= fine * (1.0 - wisps) * 0.62 * (1.0 - smoothstep(0.1, 0.6, d));
    }
    return clamp(d * mix(2.4, 8.0, fine), 0.0, 1.0) * smoothstep(0.0, 0.12, inside);
}

// Wisps too small to see from outside: from a few metres to 60 across and drawn out along
// the flight, they rush past whoever flies through.  far: distance in metres.  Returns 0
// to 1, most of it empty.
float wisp(vec3 p, float far) {
    vec3 way = vec3(cloud.sun.w, cloud.shade.w, cloud.depth.w);
    p -= way * dot(p, way) * 0.6;
    vec4 a = textureLod(noise, p / 140.0 + 0.13, 0.0), b = textureLod(noise, p / 43.0 + 0.59, 0.0);
    float fine = 1.0 - smoothstep(30.0, 110.0, far), n = 0.60 * a.r + 0.25 * a.b + 0.25 * b.g;
    if (fine > 0.0) n += fine * 0.30 * (textureLod(noise, p / 15.0 + 0.31, 0.0).g - 0.45);
    return smoothstep(0.55, 0.72, n);
}
