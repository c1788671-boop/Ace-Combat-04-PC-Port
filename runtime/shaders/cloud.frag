#version 450
#extension GL_GOOGLE_include_directive : require
// Walks through every cloud a pixel looks at, nearest first, as far as the scene behind
// it allows.  Writes light, and in alpha how much of the scene still shows through.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2D depth;
layout(set = 1, binding = 0) uniform sampler3D noise;   // r: billows, gba: finer and finer cells
layout(push_constant) uniform PC { vec4 game; } pc;     // xy: size of the picture in the game's pixels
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

float phase(float c, float g) { return (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * c, 1.5); }

void main() {
    vec2 xy = v_uv * pc.game.xy;
    vec3 dir = cloud.ahead.xyz + cloud.right.xyz * (xy.x - cloud.lens.z) / cloud.lens.x
             + cloud.down.xyz * (xy.y - cloud.lens.w) / cloud.lens.y;
    float limit = ahead_of(textureLod(depth, v_uv, 0.0).r), stretch = length(dir);
    // where the steps begin differs from pixel to pixel; cloud_mix.frag blends the four that take turns
    ivec2 one = ivec2(gl_FragCoord.xy) & 1;
    float turn = 0.125 + 0.25 * float((one.x ^ one.y) * 2 + one.y);
    float toward = dot(dir, cloud.sun.xyz) / stretch;
    // light bounces forward through a cloud: bright rims in front of the sun
    float glow = 0.75 * phase(toward, 0.1) + 0.12 * phase(toward, 0.75);
    vec3 light = vec3(0.0);
    float through = 1.0, veil = 0.0;
    int count = int(cloud.right.w), steps = int(cloud.ahead.w);
    for (int i = 0; i < count && through > 0.015; i++) {
        vec2 r = radius_of(i);
        vec3 scale = vec3(1.0 / r.x, 1.0 / r.x, 1.0 / r.y), middle = cloud.place[i].xyz;
        vec3 a = dir * scale, b = -middle * scale;
        float aa = dot(a, a), ab = dot(a, b), root = ab * ab - aa * (dot(b, b) - 1.0);
        if (root <= 0.0) continue;
        root = sqrt(root);
        float t0 = max((-ab - root) / aa, 0.0), t1 = min((-ab + root) / aa, limit);
        if (t1 <= t0) continue;
        float solid = cloud.size[i].z, whole = 2.0 * r.x;
        float thick = (3.0 + 22.0 * solid) / whole;    // light lost per metre
        float faint = smoothstep(0.0, 0.3, solid);                  // the game fades far clouds in
        // the longer the way through, the more steps; closer ones near the camera.  The last is a part of one,
        // or a faint edge would run where one more begins
        float way = t1 - t0;
        float n = max(float(steps) * clamp(way * stretch / whole, 0.25, 1.0), 4.0);
        float bend = t0 <= 0.0 ? 2.0 + cloud.lit.w : 1.0, last = 0.0;
        for (int k = 0; float(k) < n && through > 0.015; k++) {
            float u = pow(min((float(k) + turn) / n, 1.0), bend), next = pow(min((float(k) + 1.0) / n, 1.0), bend);
            float part = (next - last) * way * stretch;
            last = next;
            vec3 p = dir * (t0 + u * way) - middle;
            float d = density(p, i, r, 1.0);
            if (d <= 0.0) continue;
            float folds = wisps, far = (t0 + u * way) * stretch, close = cloud.lit.w * (1.0 - smoothstep(120.0, 420.0, far));
            if (close > 0.0) {
                float w = wisp(p, far);
                d *= mix(1.0, 0.25 + 8.0 * w, close);
                folds += close * (0.05 + 0.42 * w);             // light comes from all sides in there
            }
            float over = 0.0, before = 0.0;
            float shift = fract(turn + 0.618034 * float(k));
            for (int s = 0; s < 5; s++) {               // what stands between here and the sun
                float far = r.x * 0.05 * (pow(1.8, float(s + 1)) - 1.0);
                over += density(p + cloud.sun.xyz * mix(before, far, shift), i, r, 0.0) * (far - before);
                before = far;
            }
            over *= thick;
            float high = clamp(0.5 + 0.5 * p.z / r.y, 0.0, 1.0);
            float sun = (0.75 * exp(-over) + 0.35 * exp(-0.22 * over)) * glow;
            vec3 c = cloud.shade.rgb * (0.68 + 0.45 * high) * (0.62 + 0.8 * folds) + cloud.lit.rgb * sun * (0.44 + 0.2 * high) * (0.75 + 0.5 * folds);
            float left = exp(-d * thick * part);
            float seen = faint * exp(-far / 17000.0);      // the haze between here and there
            light += through * (1.0 - left) * c * seen;
            veil += through * (1.0 - left) * (1.0 - seen);
            through *= left;
        }
    }
    if (through < 0.015) { light /= 1.0 - through; veil /= 1.0 - through; through = 0.0; }
    out_color = vec4(light, through + veil);
}
