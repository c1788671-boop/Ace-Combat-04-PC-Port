#version 450
#extension GL_GOOGLE_include_directive : require
// The afterburner of one engine (ps2_flame.c): deep in the nozzle a ring of flames around a dark middle, and
// from there a slender, soft body of light that gets thinner and fainter behind it.  From the side it hides most of
// what is behind it; whoever looks along it looks through it, and sees the ring.
layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2D solid;   // the scene's depth
layout(push_constant) uniform PC {
    vec4 at;        // where it begins, from the camera: right, down, ahead, in game units; w: the nozzle's radius
    vec4 along;     // backwards out of the nozzle; w: how far that ends from there
    vec4 box;       // the part of the picture: left, top, right, bottom, in the game's pixels
    vec4 lens;      // 1 / focal lengths, middle of the picture
    vec4 burn;      // strength of what is behind the nozzle, and in it; time in seconds, a number of its own
    vec4 target;    // 2 / size of the target, its pixels for one of the game's; w: how much is left of it from afar
} pc;
#include "sea.glsl"

const float BACK = -2.5, END = 7.6, WIDE = 0.66, TAPER = 0.05, SOFT = 1.45;    // in radii of the nozzle, from its end on

// Colour of the light s radii behind the end of the nozzle.
vec3 light(float s, float full, float aside) {
    vec3 col;
    if (s > 0.0) {      // from the side it is pink, from behind darker and redder
        col = mix(vec3(0.74, 0.38, 0.37), vec3(0.70, 0.40, 0.47), smoothstep(-0.2, 3.0, s));
        return mix(col, vec3(0.90, 0.57, 0.70), smoothstep(0.25, 0.85, aside));
    }                   // dull red at the end of the nozzle, brightest deep in it
    col = mix(vec3(0.62, 0.30, 0.29), vec3(0.78, 0.40, 0.33), smoothstep(-0.1, -1.0, s));
    col = mix(col, vec3(0.97, 0.59, 0.33), smoothstep(-0.9, -2.0, s));
    return mix(vec3(0.80, 0.27, 0.06) * smoothstep(-0.3, -2.0, s), col, full);
}

// Flickering lines along it, at this place on its outside.
float streak(float s, float turn) {
    float time = pc.burn.z * 9.0 + pc.burn.w;
    return sea_noise(vec2(turn * 2.2 + pc.burn.w * 5.0, s * 0.45 - time)).x
         + 0.5 * sea_noise(vec2(turn * 5.0 - pc.burn.w * 3.0, s * 0.8 - time * 1.7)).x - 0.75;
}

// What burns deep in the nozzle, at this place across it, in its radii.
vec4 burner(vec2 at) {
    float time = pc.burn.z, own = pc.burn.w * 7.0, full = smoothstep(0.35, 0.9, pc.burn.x), r = length(at);
    vec2 way = at / max(r, 1e-3);
    r += 0.10 * (sea_noise(at * 7.0 + vec2(pc.burn.w * 3.0, time * 3.7)).x - 0.5)
       + 0.07 * (sea_noise(at * 17.0 - vec2(time * 5.1, pc.burn.w)).x - 0.5);        // nowhere quite round
    float lick = 0.6 * sea_noise(way * 3.1 + vec2(own, time * 2.3)).x + 0.4 * sea_noise(way * 7.7 + vec2(-time * 4.1, own)).x - 0.5;
    float back = sea_noise(way * 4.3 + vec2(time * 3.1, own + 9.0)).x - 0.5;
    float fine = 0.55 * sea_noise(at * 11.0 - way * time * 5.0 + own).x + 0.45 * sea_noise(at * 27.0 - way * time * 9.0 - own).x;
    float outer = 0.63 + 0.09 * lick, inner = 0.25 + 0.05 * back;
    float ring = smoothstep(inner - 0.20, inner + 0.16, r) * (1.0 - smoothstep(outer - 0.12, outer + 0.06, r));
    float heat = ring * (0.42 + 0.75 * fine) * mix(0.6, 1.0, full);
    vec3 col = mix(vec3(0.14, 0.07, 0.045), vec3(0.62, 0.20, 0.07), smoothstep(0.02, 0.38, heat));
    col = mix(col, vec3(0.88, 0.42, 0.17), smoothstep(0.32, 0.72, heat));
    col = mix(col, vec3(0.98, 0.60, 0.33), smoothstep(0.68, 1.0, heat));
    float cover = 1.0 - smoothstep(outer - 0.06, outer + 0.08, r);
    float halo = (1.0 - smoothstep(outer, 0.98, r)) * 0.55 * full;      // blue around it
    col = mix(vec3(0.12, 0.13, 0.34), col, cover);
    return vec4(col, max(cover, halo) * pc.burn.y);
}

void main() {
    vec3 v = vec3((gl_FragCoord.xy / pc.target.z - pc.lens.zw) * pc.lens.xy, 1.0);     // t * v is a place t ahead
    vec3 axis = pc.along.xyz, lip = pc.at.xyz + axis * pc.along.w;
    float size = pc.at.w, va = dot(v, axis), la = dot(lip, axis);
    va = abs(va) < 1e-5 ? 1e-5 : va;
    vec3 v1 = v - axis * va, l1 = lip - axis * la;          // across the axis

    // in the cone: |v1 t - l1| < wide - thin t; that is one stretch of the line of sight
    float wide = SOFT * (WIDE * size + TAPER * la), thin = SOFT * TAPER * va;
    float a = dot(v1, v1) - thin * thin, h = dot(v1, l1) - wide * thin, c = dot(l1, l1) - wide * wide, d = h * h - a * c;
    float from = -1e9, to = 1e9;
    if (a > 1e-9) {
        if (d <= 0.0) discard;
        from = (h - sqrt(d)) / a;
        to = (h + sqrt(d)) / a;
        if (wide - thin * from < 0.0) discard;
    } else {
        a = min(a, -1e-9);
        d = sqrt(max(h * h - a * c, 0.0));
        if (thin > 0.0) to = (h + d) / a; else from = (h - d) / a;
    }
    float t0 = (la + BACK * size) / va, t1 = (la + END * size) / va;
    bool deep = va < 0.0 && t0 < to;                        // looking at the end it begins at
    from = max(from, max(min(t0, t1), 0.01));
    to = min(to, max(t0, t1));
    if (from >= to) discard;

    float behind = 1.0 / nearness(max(texelFetch(solid, ivec2(gl_FragCoord.xy), 0).r, 0.0));
    float through = la / va;                                // where it passes the end of the nozzle
    float open = va < 0.0 && through > 0.0
               ? (1.0 - smoothstep(0.93, 1.0, length(v1 * through - l1) / size)) * smoothstep(-0.35, -0.2, (behind - through) / size) : 0.0;

    vec3 u = normalize(abs(axis.y) < 0.8 ? cross(axis, vec3(0.0, 1.0, 0.0)) : cross(axis, vec3(1.0, 0.0, 0.0))), w = cross(axis, u);
    float full = smoothstep(0.35, 0.9, pc.burn.x), far = length(v), aside = length(v1) / far;       // 0: along it, 1: from the side
    vec3 sum = vec3(0.0);       // light
    float past = 1.0;           // what is left of all behind it
    if (deep && open > 0.0) {
        vec3 p = v1 * t0 - l1;
        vec4 b = burner(vec2(dot(p, u), dot(p, w)) / size);
        sum = b.rgb * b.a * open;
        past = 1.0 - b.a * open;
    }
    vec3 pf = v1 * to - l1, pn = v1 * from - l1;
    float lines = 1.0 + 0.10 * (streak((to * va - la) / size, atan(dot(pf, w), dot(pf, u))) + streak((from * va - la) / size, atan(dot(pn, w), dot(pn, u))));
    for (int part = 0; part < 2; part++) {                  // what is in the nozzle, then what is behind it
        float t2 = part == 0 ? max(from, through) : va < 0.0 ? from : max(from, through);
        float t3 = part == 0 ? to : min(va < 0.0 ? min(to, through) : to, behind);
        if (part == 0 && open <= 0.0 || t2 >= t3) continue;
        const int STEPS = 10;
        float along = (t3 - t2) / float(STEPS), way = along * far / size * aside;       // it is as thick from every side, but not lengthwise
        for (int i = 0; i < STEPS; i++) {
            float t = t3 - (float(i) + 0.5) * along, s = (t * va - la) / size;
            float edge = length(v1 * t - l1) / (size * (WIDE - TAPER * s)) * (1.0 + 0.08 * smoothstep(-2.2, 0.0, s));
            float thick = 1.0 - smoothstep(0.70, SOFT, edge);
            float dense = s > 0.0 ? 0.95 * (1.0 - s / END) * pc.burn.x : mix(1.7, 2.6, smoothstep(-2.3, -1.0, s)) * mix(0.35, 1.0, pc.burn.x) * pc.burn.y;
            float cover = (1.0 - exp(-dense * thick * way * 1.5)) * (part == 0 ? open : 1.0);
            vec3 col = mix(light(s, full, aside) * lines, s > 0.0 ? vec3(0.34, 0.32, 0.56) : vec3(0.10, 0.13, 0.38), smoothstep(0.78, 1.20, edge));
            sum = mix(sum, col, cover);
            past *= 1.0 - cover;
        }
    }
    float cover = 1.0 - past;
    // the shocks: soft darker spots along its axis, which merge when it is seen from nearly behind
    float mid = clamp(dot(v1, l1) / max(dot(v1, v1), 1e-9), from, to), s = (mid * va - la) / size, edge = length(v1 * mid - l1) / (size * (WIDE - TAPER * s));
    float spot = (0.5 + 0.5 * cos(6.2831853 * (s / (s > 0.0 ? 0.94 : 1.33) + 0.266))) * (1.0 - smoothstep(0.0, 0.8, edge));
    sum *= 1.0 - full * spot * vec3(0.17, 0.12, 0.09) * smoothstep(0.10, 0.40, aside);
    float left = pc.target.w * (1.0 - fog_at(sea.depth.x / pc.at.z - sea.depth.y))
               * (1.0 + 0.08 * (sea_noise(vec2(pc.burn.z * 14.0, pc.burn.w)).x - 0.5));
    if (cover * left < 0.002) discard;
    out_color = vec4(sum / max(cover, 1e-3), min(cover * left, 1.0));
}
