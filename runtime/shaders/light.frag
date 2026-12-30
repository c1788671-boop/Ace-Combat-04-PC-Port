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
layout(set = 4, binding = 0) uniform sampler2D squares; // how bright it is around each place (around.frag)
layout(push_constant) uniform PC {
    vec4 area;      // used part of the images (uv), width of a pixel over its height, glow level of a 448-line picture
    float clouded;  // 1: `cover` holds clouds
    float left;     // where this player's half of a split screen begins (uv), otherwise 0
    float shaded;   // 1: contact.frag was here, but not in the cockpit, which is drawn later
    float smoked;   // 1: puff.frag was here
} pc;
#include "sea.glsl"

const float GLOW = 0.5, CONTRAST = 0.35, LOCAL = 0.5, BLUE = 0.22;
const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

#include "contact.glsl"

// Four taps hide the squares of the small levels.  They keep a whole one away from the edges of what this
// player sees: the next smaller level is read too, and half a square of that must not lie outside.
vec4 four(sampler2D from, vec2 uv, float level, vec2 lo, vec2 hi) {
    vec2 texel = 1.0 / vec2(textureSize(from, int(level))), t = 0.75 * texel;
    lo += texel;
    hi -= texel;
    return 0.25 * (textureLod(from, clamp(uv + t, lo, hi), level) + textureLod(from, clamp(uv - t, lo, hi), level)
                 + textureLod(from, clamp(uv + vec2(t.x, -t.y), lo, hi), level)
                 + textureLod(from, clamp(uv + vec2(-t.x, t.y), lo, hi), level));
}

vec3 blurred(vec2 uv, float level) {
    level = min(pc.area.w + level, float(textureQueryLevels(scene) - 1));
    return four(scene, uv, level, vec2(pc.left, 0.0), pc.area.xy).rgb;
}

// How bright it is around a place that is y bright itself.  What is much nearer than it does not count: a dark
// frame would leave a pale band along itself, a bright wing a dark one.  What is hidden there passes for as bright
// as this place.  Much nearer: at less than a third of the distance, and than 2 km for the sky.
const float STEPS = 7.0;        // as in around.frag and ps2_video.c
float around(vec2 uv, float q, float y) {
    float step_ = min(log(1.0 + 3e4 * max(q, 0.0)), STEPS - 0.001), n = floor(step_);
    vec2 fit = vec2(textureSize(depth, 0)) / (8.0 * sea.view.z * vec2(textureSize(squares, 0))), from = vec2(n / STEPS, 0.0);
    vec4 two = four(squares, uv * fit + from, 1.5, vec2(pc.left, 0.0) * fit + from, pc.area.xy * fit + from);
    vec2 s = mix(two.xy, two.zw, min(1.2 * (step_ - n), 1.0));      // soon all of the next: a thing must not leave out itself
    return s.x + (1.0 - s.y) * y;
}

#include "glass.glsl"
#include "lens.glsl"
#include "oil.glsl"
#include "rain.glsl"

// How far from the sun one looks here, as an angle.
float from_sun() {
    vec3 v = vec3((gl_FragCoord.xy / sea.view.z - sea.l_lens.zw) * sea.l_lens.xy, 1.0);
    return acos(clamp(dot(v, sea.l_to.xyz) / length(v), -1.0, 1.0));
}

// The sun lights up the haze around it: what lies far away, and the sky right over the horizon.
vec3 sun_in_haze(vec3 c, float z) {
    vec3 v = vec3((gl_FragCoord.xy / sea.view.z - sea.l_lens.zw) * sea.l_lens.xy, 1.0);
    float stretch = length(v), much = z > SKY ? 1.0 - clear_after(stretch / (4.92 * nearness(z))) : exp(-max(dot(v, sea.l_up.xyz) / stretch, 0.0) / 0.07);
    float off = from_sun();
    vec3 light = sea.l_glow.w * much * sea.l_glow.rgb * (0.45 * exp(-off / 0.12) + 0.25 * exp(-off / 0.45));
    c = min(c, 1.0);
    return sqrt(1.0 - (1.0 - c * c) * exp(-light));
}

// How the picture is developed.  deep: how much contrast it gets.
vec3 developed(vec3 c, float deep) {
    c *= sea.l_white.rgb;
    // neither purple nor pink, but for strong colours, which are paint or fire
    float most = max(c.r, max(c.g, c.b)), purple = max(0.52 * c.r + 0.48 * c.b - c.g, 0.0), red = smoothstep(-1.0, 1.0, (c.r - c.b) / max(purple, 1e-3));
    purple *= 1.0 - red * smoothstep(0.25, 0.5, (c.r - c.g) / max(most, 1e-3));
    c += sea.l_tone.z * purple * mix(vec3(-0.74, 0.56, -0.12), vec3(-0.12, 0.56, -0.74), red);
    float y = dot(c, LUMA);
    c = max(mix(vec3(y), c, 1.0 + sea.l_tone.y), 0.0) * mix(1.0, y * (3.0 - 2.0 * y), deep);
    // the brightest parts keep their colour and shape
    float high = max(c.r, max(c.g, c.b)), over = max(high - 0.75, 0.0);
    return c * (1.0 - over * over / (over + 0.6) / max(high, 1e-3));
}

// The game's wings are as thin as paper.  A real one has round edges, and there a thin line shines in the light from all
// around: without it a dark aircraft is lost in front of the haze over the sea.  seen: how much of it no cloud hides.
// The black smoke of a wreck hides it too: there it is as dark behind the edge as before it.
vec3 on_edges(vec3 c, vec2 uv, float z, float seen) {
    float q = nearness(z);
    if (z <= SKY || q > 0.04 || q < 0.003 || is_tree(z)) return c;      // between the cockpit and 70 metres
    vec2 wide = 0.4 * sea.view.z * vec2(1.0, pc.area.z) / vec2(textureSize(depth, 0)), to = vec2(0.0);
    vec2 first = vec2(pc.left, 0.0) + (floor(0.875 * sea.view.z) + 0.5) / vec2(textureSize(depth, 0));      // the ground right before the camera leaves those before open
    float open = 0.0;
    for (int i = 0; i < 8; i++) {
        vec2 way = vec2(cos(0.785398 * float(i)), sin(0.785398 * float(i)));
        float there = nearness(textureLod(depth, clamp(uv + way * wide, first, pc.area.xy), 0.0).r);
        float off = 1.0 - smoothstep(0.35, 0.7, max(there, 0.0) / q);
        to += off * way;
        open += off;
    }
    seen *= smoothstep(0.5, 3.0, open) * length(to) / max(open, 1e-3);
    if (seen <= 0.0) return c;
    if (pc.smoked > 0.0) {
        vec2 off = 3.0 * wide * normalize(to);
        float out_ = dot(textureLod(scene, clamp(uv + off, first, pc.area.xy), 0.0).rgb, LUMA), in_ = dot(textureLod(scene, clamp(uv - off, first, pc.area.xy), 0.0).rgb, LUMA);
        seen *= smoothstep(0.02, 0.08, abs(out_ - in_) + 1.5 * max(out_ - 0.12, 0.0));
    }
    vec3 n = normalize(vec3(normalize(to), -0.7)), p = vec3((gl_FragCoord.xy / sea.view.z - sea.l_lens.zw) * sea.l_lens.xy, 1.0) / (4.92 * q);
    float sun = max(dot(n, sea.sun.xyz), 0.0) * (0.42 + 0.58 * past_clouds(out_there(p), 60.0)), up = dot(reflect(vec3(0.0, 0.0, 1.0), n), sea.up.xyz);
    vec3 light = sea.sunlight.rgb * sun + mix(sea.below.rgb, sea.above.rgb, 0.5 + 0.5 * dot(n, sea.up.xyz));
    vec3 around = mix(sea.c_ground.rgb, mix(sea.c_line.rgb, sea.c_sky.rgb, smoothstep(0.0, 0.7, up)), smoothstep(-0.2, 0.2, up));
    return max(c, mix(c, 0.45 * light + 0.35 * around, 0.7 * seen));
}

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
    if (sea.l_glow.w > 0.0) c = mix(c, sun_in_haze(c, z), 0.3 + 0.7 * cloud.a);
    if (sea.g_rain.w > 0.0) c = max(c + rain_air(uv, here.rgb), 0.0);
    if (sea.g_up.w > 0.0) c = snow_air(uv, c, sea.g_up.w);
    c = min(c * (1.0 - water.x) + water.yzw, 1.0);
    // clouds, waves and folds in the ground stand out from what is around them
    // (but clouds that close the sky, and thick mist, are bright enough beside a dark mountain)
    float y = dot(here.rgb, LUMA), about = around(uv, nearness(z), y);
    float misty = sea.reach.w < 1.5 ? 0.0 : z > SKY ? 1.0 - clear_after(1.0 / (4.92 * max(nearness(z), 1e-6))) : 1.0;
    c *= 1.0 + LOCAL * clamp((y - about) / max(about, 0.15), -0.15, mix(0.4, 0.1, (1.0 - cloud.a) * sea.l_shady.w + misty));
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
    c += smoothstep(0.03, 0.25, y) * (y - 0.45) * vec3(0.06, 0.01, -0.05) * (sea.l_glow.w > 0.0 ? 0.4 : 1.0);     // warmer lights, cooler darks
    if (sea.l_tone.z > 0.0) c = developed(c, sea.l_tone.x * (1.0 - smoothstep(0.02, 0.04, nearness(z))));      // the cockpit is dark enough
    if (z <= SKY) c += (1.0 - c) * cloud.a * smoothstep(0.80, 1.0, min(here.r, min(here.g, here.b))) * smoothstep(0.30, 0.15, from_sun());    // the sun itself is white, but not a fire before the sky
    c = on_edges(c, uv, z, cloud.a);
    if (sea.g_oil.x > 0.0) c = oil_before(c, v_uv);
    out_color = vec4(c + (hash(gl_FragCoord.xy + 17.0) - 0.5) / 255.0, here.a);    // noise hides steps between 8-bit colours
}
