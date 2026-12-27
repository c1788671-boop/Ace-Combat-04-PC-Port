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
    float shaded;   // 1: contact.frag was here, but not in the cockpit, which is drawn later
} pc;
#include "sea.glsl"

const float GLOW = 0.5, CONTRAST = 0.35, LOCAL = 0.5, BLUE = 0.22;
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

#include "contact.glsl"

vec3 blurred(vec2 uv, float level) {    // four taps hide the squares of the small levels
    level = min(pc.area.w + level, float(textureQueryLevels(scene) - 1));
    vec2 texel = 1.0 / vec2(textureSize(scene, int(level))), t = 0.75 * texel, edge = pc.margin * texel;
    vec2 lo = vec2(pc.left, 0.0) + edge, hi = pc.area.xy - edge;
    return 0.25 * (textureLod(scene, min(uv + t, hi), level).rgb + textureLod(scene, max(uv - t, lo), level).rgb
                 + textureLod(scene, clamp(uv + vec2(t.x, -t.y), lo, hi), level).rgb
                 + textureLod(scene, clamp(uv + vec2(-t.x, t.y), lo, hi), level).rgb);
}

// How much of what is around this place belongs to an aircraft or the like, much nearer than it: a dark
// one would leave a light seam around itself.  A block of four pixels looks at four times many places, and
// each block at the same ones: chosen anew for each, they would leave a grain on the sky.
float in_front(vec2 uv, float q, int many) {
    float sum = 0.0;
    ivec2 p = ivec2(gl_FragCoord.xy) & 1;
    vec2 size = vec2(textureSize(depth, 0)), round = vec2(size.y / size.x / pc.area.z, 1.0) * 0.09 * pc.area.y;
    for (int i = 0; i < many; i++) {
        float n = float(4 * i + p.x + 2 * p.y), out_ = (n + 0.5) / float(4 * many), a = n * 2.3999632;
        vec2 to = uv + vec2(cos(a), sin(a)) * sqrt(out_) * round;
        float there = nearness(textureLod(depth, clamp(to, vec2(pc.left, 0.0), pc.area.xy), 0.0).r);
        sum += there < 0.04 && there > 3.0 * q + 1e-4 ? 1.0 - out_ : 0.0;       // further out it counts less
    }
    return sum / (0.5 * float(many));
}

#include "glass.glsl"
#include "lens.glsl"
#include "oil.glsl"
#include "rain.glsl"

void main() {
    vec2 uv = v_uv;
    vec4 water = vec4(0.0);
    if (sea.wind.w > 0.0) water = glass_water(uv);
    else if (sea.g_area.w > 0.0) water = lens_water(uv);
    vec4 here = textureLod(scene, uv, 0.0);
    float z = textureLod(depth, uv, 0.0).r, gain = 1.0, shade = 1.0;
    if (z > SKY) {
        gain = haze_gain(z);
        if (pc.shaded == 0.0 || nearness(z) > 0.04) shade = contact_shade(uv, z);
    }
    shade = of_four(shade);
    vec3 c = max(sea.fog.rgb + (here.rgb - sea.fog.rgb) * gain, 0.0) * shade;
    vec4 cloud = pc.clouded > 0.0 ? textureLod(cover, uv, 0.0) : vec4(0.0, 0.0, 0.0, 1.0);
    if (cloud.a < 0.999) {      // only what is behind the cloud has that haze and those shadows
        vec3 behind = max(here.rgb - cloud.rgb - cloud.a * sea.fog.rgb, -cloud.a * sea.fog.rgb);
        c = max(here.rgb - cloud.a * sea.fog.rgb - behind + (cloud.a * sea.fog.rgb + behind * gain) * shade, 0.0);
    }
    if (sea.g_rain.w > 0.0) c = max(c + rain_air(uv, here.rgb), 0.0);
    c = min(c * (1.0 - water.x) + water.yzw, 1.0);
    // clouds, waves and folds in the ground stand out from what is around them
    float around = dot(blurred(uv, 4.5), LUMA), y = dot(here.rgb, LUMA);
    float apart = clamp((y - around) / max(around, 0.15), -0.15, 0.4);
    float near = of_four(apart > 0.02 ? in_front(uv, nearness(z), 12) : 0.0);
    near = of_four(near > 0.0 && apart > 0.02 ? in_front(uv, nearness(z), 40) : 0.0);      // where there is something, a closer look
    if (apart > 0.0) apart *= 1.0 - smoothstep(0.0, 0.3, near);
    c *= 1.0 + LOCAL * apart;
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
    if (sea.g_oil.x > 0.0) c = oil_before(c, v_uv);
    out_color = vec4(c + (hash(gl_FragCoord.xy + 17.0) - 0.5) / 255.0, here.a);    // noise hides steps between 8-bit colours
}
