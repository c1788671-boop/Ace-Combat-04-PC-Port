#version 450
#extension GL_GOOGLE_include_directive : require
// Modern lighting for the finished 3D picture, drawn before the HUD: thinner
// haze, contact shadows from the depth buffer, glow around lights, and more
// contrast.  Alpha is passed through: the game uses it later.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2D scene;   // with smaller and smaller copies as its levels
layout(set = 1, binding = 0) uniform sampler2D depth;
layout(set = 3, binding = 0) uniform sampler2D cover;   // the clouds' own light; alpha: how much of the scene they leave
layout(push_constant) uniform PC {
    vec4 area;      // used part of the images (uv), width of a pixel over its height, glow level of a 448-line picture
    float clouded;  // 1: `cover` holds clouds
    float left;     // where this player's half of a split screen begins (uv), otherwise 0
    float margin;   // how far the blurs stay away from the edges, in pixels of their level
} pc;
#include "sea.glsl"

const float SHADOW = 0.8, GLOW = 0.5, CONTRAST = 0.35, LOCAL = 0.5, BLUE = 0.22;
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

float hash(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }

// How much of the light from around is blocked, 0 to 1.  A flat surface is a
// straight line in 1/distance, so two opposite neighbours that average nearer
// than the middle mean a corner or crease.
float contact(vec2 uv, float q) {
    vec2 size = vec2(textureSize(depth, 0));
    float height = size.y * pc.area.y, turn = hash(gl_FragCoord.xy) * 6.2831853, sum = 0.0;
    const int PAIRS = 12;
    for (int i = 0; i < PAIRS; i++) {
        float r = 0.045 * sqrt((float(i) + 0.5) / float(PAIRS)), a = turn + float(i) * 2.3999632;
        vec2 step = vec2(cos(a) / pc.area.z, sin(a)) * r * height / size;
        vec2 u0 = uv + step, u1 = uv - step;
        if (any(greaterThan(max(u0, u1), pc.area.xy)) || any(lessThan(min(u0, u1), vec2(pc.left, 0.0)))) continue;
        float z0 = textureLod(depth, u0, 0.0).r, z1 = textureLod(depth, u1, 0.0).r;
        if (min(z0, z1) <= SKY) continue;                         // open sky blocks nothing
        float q0 = nearness(z0), q1 = nearness(z1);
        float bend = (0.5 * (q0 + q1) - q) / (q * r);
        float jump = max(q0, q1) / q - 1.0;                       // something else in front, not a crease
        sum += smoothstep(0.03, 0.7, bend) * (1.0 - smoothstep(2.0 * r, 6.0 * r, jump));
    }
    return sum / float(PAIRS);
}

vec3 blurred(vec2 uv, float level) {    // four taps hide the squares of the small levels
    level = min(pc.area.w + level, float(textureQueryLevels(scene) - 1));
    vec2 texel = 1.0 / vec2(textureSize(scene, int(level))), t = 0.75 * texel, edge = pc.margin * texel;
    vec2 lo = vec2(pc.left, 0.0) + edge, hi = pc.area.xy - edge;
    return 0.25 * (textureLod(scene, min(uv + t, hi), level).rgb + textureLod(scene, max(uv - t, lo), level).rgb
                 + textureLod(scene, clamp(uv + vec2(t.x, -t.y), lo, hi), level).rgb
                 + textureLod(scene, clamp(uv + vec2(-t.x, t.y), lo, hi), level).rgb);
}

#include "glass.glsl"

void main() {
    vec2 uv = v_uv;
    vec4 water = vec4(0.0);
    if (sea.wind.w > 0.0) water = glass_water(uv);
    vec4 here = textureLod(scene, uv, 0.0);
    float z = textureLod(depth, uv, 0.0).r, gain = 1.0, shade = 1.0;
    if (z > SKY) {
        gain = haze_gain(z);
        shade = 1.0 - SHADOW * (1.0 - fog_at(z)) * contact(uv, nearness(z));
    }
    vec3 c = max(sea.fog.rgb + (here.rgb - sea.fog.rgb) * gain, 0.0) * shade;
    vec4 cloud = pc.clouded > 0.0 ? textureLod(cover, uv, 0.0) : vec4(0.0, 0.0, 0.0, 1.0);
    if (cloud.a < 0.999) {      // only what is behind the cloud has that haze and those shadows
        vec3 behind = max(here.rgb - cloud.rgb - cloud.a * sea.fog.rgb, -cloud.a * sea.fog.rgb);
        c = max(here.rgb - cloud.a * sea.fog.rgb - behind + (cloud.a * sea.fog.rgb + behind * gain) * shade, 0.0);
    }
    c = c * (1.0 - water.x) + water.yzw;
    // clouds, waves and folds in the ground stand out from what is around them
    float around = dot(blurred(uv, 4.5), LUMA), y = dot(here.rgb, LUMA);
    c *= 1.0 + LOCAL * clamp((y - around) / max(around, 0.15), -0.15, 0.4);
    vec3 halo = vec3(0.0);
    for (int i = 1; i <= 5; i++) {
        vec3 b = blurred(uv, float(i));
        halo += b * smoothstep(0.72, 1.0, max(b.r, max(b.g, b.b))) / 5.0;
    }
    c += GLOW * halo * (1.0 - c);
    y = dot(c, LUMA);
    c = mix(vec3(y), c, 1.0 - BLUE * smoothstep(0.0, 0.25, (c.b - c.r)));   // the haze is less blue
    c *= mix(1.0, y * (3.0 - 2.0 * y), CONTRAST * smoothstep(0.08, 0.4, y));                          // deeper darks, brighter lights
    y = dot(c, LUMA);
    c += smoothstep(0.03, 0.25, y) * (y - 0.45) * vec3(0.06, 0.01, -0.05);                   // warmer lights, cooler darks
    out_color = vec4(c + (hash(gl_FragCoord.xy + 17.0) - 0.5) / 255.0, here.a);    // noise hides steps between 8-bit colours
}
