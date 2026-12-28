// What the clouds leave of smoke, trails and fire, which are drawn after them.
// way: the picture that cloud_way.frag draws.  Five places along each line of sight, 12 bits each, and what is hidden from
// one to the next, 8 bits each: x: 1st, 2nd; y: 3rd, 4th; z: 5th, hidden up to the 2nd; w: up to the 3rd, 4th, 5th.
const float WAY = 32000.0, WAY_UNIT = WAY / (4095.0 * 4095.0);      // metres that it reaches, and that a code of 1 stands for
float way_code(float ahead) { return floor(4095.0 * sqrt(clamp(ahead / WAY, 0.0, 1.0)) + 0.5); }

// The light of the clouds in front of a thing, and in alpha what they leave of it.  uv: a place in that picture, ahead: how
// far away the thing is there, in metres.  clouds: the picture of cloud.frag.  haze: its colour there.
vec4 clouds_before(sampler2D way, sampler2D clouds, vec2 uv, float ahead, vec3 haze) {
    vec2 size = vec2(textureSize(way, 0)), fine = vec2(textureSize(clouds, 0)), at = max(uv * size - 0.5, 0.0), f = fract(at);
    float here = ahead / WAY_UNIT, hidden = 0.0, far = 0.0;     // distances: squares of the code
    vec4 light = vec4(0.0);
    for (int i = 0; i < 4; i++) {       // the lines of sight around it may run through different clouds: so each by itself
        ivec2 k = ivec2(i & 1, i >> 1), p = ivec2(at) + k;
        uvec4 w = uvec4(texelFetch(way, p, 0));
        vec4 from = vec4(w.x & 4095u, w.x >> 12, w.y & 4095u, w.y >> 12), to = vec4(from.yzw, w.z & 4095u);
        from *= from;
        to *= to;
        vec4 hides = vec4(w.z >> 12, w.w & 255u, w.w >> 8 & 255u, w.w >> 16) / 255.0 * clamp((here - from) / max(to - from, 1.0), 0.0, 1.0);
        vec2 near = mix(1.0 - f, f, vec2(k));
        float h = dot(hides, vec4(near.x * near.y));
        if (h <= 0.0) continue;
        hidden += h;
        far += near.x * near.y * dot(hides, 0.5 * (from + to));
        vec4 c = textureLod(clouds, (floor((vec2(p) + 0.5) / size * fine - 0.5) + 1.0) / fine, 0.0);  // four pixels, whose steps begin at different places
        light += h * vec4(c.rgb, 1.0 - c.a);        // where something solid stands in front there is no cloud in it: then it does not count
    }
    if (hidden <= 0.0) return vec4(0.0, 0.0, 0.0, 1.0);
    return vec4(hidden * mix(haze, light.rgb / max(light.a, 1e-4), exp(-WAY_UNIT * far / hidden / 17000.0)), 1.0 - hidden);
}

// Smoke takes on their light, and covers what is behind it as before; but what is hidden covers nothing.
float covers(float left) { return smoothstep(0.0, 0.04, left); }
