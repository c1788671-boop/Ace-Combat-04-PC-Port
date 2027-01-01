#version 450
#extension GL_GOOGLE_include_directive : require
// Walks through the layer of clouds along each line of sight, as far as the scene behind
// it allows.  Writes light, and in alpha how much of the scene still shows through.
layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;
layout(set = 0, binding = 0) uniform sampler2D depth;
layout(set = 1, binding = 0) uniform sampler3D noise;
layout(set = 3, binding = 0) uniform sampler2D map;
layout(set = 4, binding = 0) uniform sampler2D scene;
layout(set = 5, binding = 0) uniform sampler2D plain;   // when there are meteors in the sky: the sky without them
layout(push_constant) uniform PC { vec4 game; } pc;     // xy: size of the target in the game's pixels; z: 1 when there are meteors in the sky;
                                                        // w: half the width of this player's view, which is only a part of the target
#include "cloud_body.glsl"
#include "sky.glsl"

float phase(float c, float g) { return (1.0 - g * g) / pow(1.0 + g * g - 2.0 * g * c, 1.5); }

// What things turn to in the haze, looking along a way.
vec3 haze_along(vec3 way) {
    float at = clamp(way.z * 100.0 + 16.0, 0.0, 46.999);
    int i = int(at);
    vec3 c = mix(cloud.haze[i].rgb, cloud.haze[i + 1].rgb, at - float(i));
    c = mix(mix(c, cloud.high.rgb, smoothstep(0.31, 0.7071, way.z)), cloud.fog.rgb, smoothstep(0.09, 0.16, -way.z));
    return beside_sun(c, dot(way, cloud.sun.xyz), cloud.sun.z, cloud.high.rgb, cloud.glow);
}

// 1 at a meteor and for 2 pixels around it: cloud_mix.frag blends pixels that lie together.
float meteor() {
    vec2 one = v_uv / gl_FragCoord.xy;
    float most = 0.0;
    for (int k = 0; k < 25; k++) {
        vec2 at = v_uv + one * vec2(k % 5 - 2, k / 5 - 2);
        vec3 more = textureLod(scene, at, 0.0).rgb - textureLod(plain, at, 0.0).rgb;
        most = max(most, max(more.r, max(more.g, more.b)));
    }
    return smoothstep(0.001, 0.003, most);
}

// The sky around here without what is small in it: the sun's star, and the pale streaks of the highest clouds.  Two places opposite each
// other at a time, both of them sky: so whatever gets evenly brighter towards one side stays as it is.  w: how many of them there are.
vec4 sky_about(vec2 xy) {
    vec4 sum = vec4(0.0);
    // not the outermost dots, which are not always sky.  Beyond them there is another player's view, or nothing at all
    vec2 wide = min(cloud.lens.zw, pc.game.xy - cloud.lens.zw) - 6.0;
    wide.x = min(wide.x, pc.game.w - 6.0);
    for (int k = 0; k < 10; k++) {
        float far = 0.012 * exp2(0.36 * float(k)), turn = 2.4 * float(k);
        vec2 off = far * vec2(cos(turn), sin(turn)) * cloud.lens.xy, a = xy + off, b = xy - off;
        bool sky = all(lessThan(max(abs(a - cloud.lens.zw), abs(b - cloud.lens.zw)), wide));
        a /= pc.game.xy;
        b /= pc.game.xy;
        vec4 there = max(textureGather(depth, a), textureGather(depth, b));     // and nothing right beside them
        if (sky && max(max(there.x, there.y), max(there.z, there.w)) <= cloud.depth.z)
            sum += vec4(0.5 * (textureLod(scene, a, 0.0).rgb + textureLod(scene, b, 0.0).rgb), 1.0);
    }
    return 0.1 * sum;
}

void main() {
    vec2 xy = v_uv * pc.game.xy;
    vec3 dir = cloud.ahead.xyz + cloud.right.xyz * (xy.x - cloud.lens.z) / cloud.lens.x
             + cloud.down.xyz * (xy.y - cloud.lens.w) / cloud.lens.y;
    float stretch = length(dir), z = textureLod(depth, v_uv, 0.0).r, limit = ahead_of(z) * stretch;
    vec3 way = dir / stretch;
    vec2 t = layer_on(way, limit);
    // where the steps begin differs from pixel to pixel; cloud_mix.frag blends the four that take turns
    ivec2 one = ivec2(gl_FragCoord.xy) & 1;
    float turn = 0.125 + 0.25 * float((one.x ^ one.y) * 2 + one.y);
    float toward = dot(way, cloud.sun.xyz);
    // light bounces forward through a cloud: bright rims in front of the sun
    float glow = 1.0 * phase(toward, 0.1) + 0.16 * phase(toward, 0.75);
    vec3 light = vec3(0.0), snow = cloud.snow.w > 0.0 ? 1.02 * haze_along(normalize(vec3(way.xy, clamp(way.z, 0.0, 0.10)))) : vec3(0.0);
    float through = 1.0, haze = 0.0, at = t.x;
    snow_begin(way, limit);
    int near = 0;                                       // steps until there may be no cloud any more
    for (int k = 0; k < 900 && at < t.y && through > 0.015; k++) {
        float part = stride(at), far = at + 0.5 * float(LEAP) * part;
        if (near == 0 && within(way.z * far - cloud.layer.x, cover(way * far, float(LEAP) * part)) < -0.1) { at += float(LEAP) * part; continue; }
        near = near == 0 ? LEAP - 1 : near - 1;
        part = min(part, t.y - at);
        far = at + turn * part;
        at += part;
        vec3 p = way * far;
        float fine = detail(far), d = density(p, fine, part);
        if (d <= 0.0) continue;
        float folds = mix(0.5, wisps, fine);
        float close = 1.0 - smoothstep(20.0, 450.0, far);
        float over = 0.0, before = 0.0, shift = fract(turn + 0.618034 * float(k));
        for (int s = 0; s < 5 && !of_ice; s++) {        // what stands between here and the sun
            float on = 45.0 * (pow(1.8, float(s + 1)) - 1.0);
            over += density(p + cloud.sun.xyz * mix(before, on, shift), 0.0, part) * (on - before);
            before = on;
        }
        over *= THICK;
        float high = clamp((p.z - cloud.layer.x + cloud.layer.z) / (cloud.layer.y + cloud.layer.z), 0.0, 1.0);
        // thin veils have not enough in them to throw as much light back as a thick cloud
        float sun = (0.60 * exp(-over) + 0.40 * exp(-0.20 * over)) * (1.0 - 0.45 * exp(-2.0 * over)) * (1.0 - 0.45 * close) * glow;
        float bright = (0.24 + 0.20 * high) * (0.70 + 0.6 * folds) + 0.88 * sun * (0.80 + 0.4 * folds);
        if (cloud.shade.w > 0.0) {      // from below a closed sky is bright where it is thin, and dark where it is thick
            vec2 much = cover(p, part);
            bright += cloud.shade.w * (1.5 - 1.1 * much.r * (0.3 + 0.7 * much.g)) * (1.0 - high) * (0.70 + 0.6 * folds);
        }
        vec3 c = mix(cloud.shade.rgb, cloud.lit.rgb, bright);
        // ice is so thin that the sun lights all of it
        if (of_ice) c = 0.45 * cloud.shade.rgb + (0.30 + 0.45 * phase(toward, 0.1)) * (0.4 + 0.6 * exp(-0.4 * d * THICK * (cloud.layer.x + cloud.layer.y - p.z) / max(cloud.sun.z, 0.05))) * cloud.lit.rgb;
        float left = exp(-d * THICK * part);
        float seen = exp(-pow(far / cloud.fog.w, 1.4));     // the haze between here and there
        if (snow_at < min(far, snow_end)) {                 // and the snow
            float before = snow_left;
            while (snow_at < min(far, snow_end)) snow_step(way, far, turn);
            light += through * (before - snow_left) * snow;
        }
        light += through * snow_left * (1.0 - left) * c * seen;
        haze += through * snow_left * (1.0 - left) * (1.0 - seen);
        through *= left;
    }
    // the glow around the sun: light that is bounced only a little aside has the same way through it, wherever that happens
    if (of_ice) light += 0.075 * phase(toward, 0.75) * -log(through) * through * (1.0 - haze / max(1.0 - through, 1e-4)) * cloud.lit.rgb;
    if (through < 0.015) { light /= 1.0 - through; haze /= 1.0 - through; through = 0.0; }
    float lost = smoothstep(0.80, 0.98, haze / max(1.0 - through, 0.004));      // how much of the clouds is only haze
    if (through > 0.0 && snow_at < snow_end) {
        float before = snow_left;
        while (snow_at < snow_end) snow_step(way, snow_end, turn);
        light += through * (before - snow_left) * snow;
    }
    through *= snow_left;
    if (z <= cloud.depth.z) {
        // Before the sky the haze is the sky itself.  But a cloud hides the meteors in it: there it is the sky without them.
        float hidden = pc.game.z > 0.0 && haze > 0.004 ? haze * meteor() : 0.0;
        // And as long as it is not lost in the haze itself, it hides the sun's star and the highest clouds: there it is the sky around.
        float part = haze > 0.004 ? (haze - hidden) * (1.0 - lost) : 0.0;
        light += hidden * textureLod(plain, v_uv, 0.0).rgb;
        vec4 around = part > 0.0 ? part * sky_about(xy) : vec4(0.0);
        out_color = vec4(light + around.rgb, through + haze - hidden - around.a);
    } else out_color = vec4(light + haze * haze_along(way), through);
}
