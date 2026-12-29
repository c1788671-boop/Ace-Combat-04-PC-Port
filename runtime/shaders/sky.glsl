// What sea.glsl and cloud.frag both do to the colours of the sky.

// In some missions the game paints the sky white all over when one looks towards the sun, which is lost in it.  Here only the
// sun is white, and the sky gets darker away from it.  The light gathers around a low sun, above all where the sky is white
// even high up; far from it such a sky gets the colour that it has there.
// toward: cosine of the angle to the sun; way_up: sine of its height; high: the sky 45 degrees up; glow: the colour of the
// sun's light, w: how much of it there is.
vec3 beside_sun(vec3 c, float toward, float way_up, vec3 high, vec4 glow) {
    const vec3 GREY = vec3(0.2126, 0.7152, 0.0722);
    if (glow.w <= 0.0) return c;
    float white = min(c.r, min(c.g, c.b)), off = acos(clamp(toward, -1.0, 1.0)), low = 1.0 - smoothstep(0.15, 0.35, way_up);
    vec3 light = glow.rgb / max(glow.r, max(glow.g, glow.b));
    vec3 day = c * mix(vec3(1.0), pow(light, vec3(0.75)) * mix(0.70, 0.98, exp(-off / 0.3)), glow.w * smoothstep(0.55, 1.0, white));
    if (low <= 0.0) return day;
    float much = mix(0.35, 0.90, smoothstep(0.50, 0.75, min(high.r, min(high.g, high.b))));
    float near = mix(exp(-off / 0.3), exp(-pow(off / 0.17, 1.3)), much), y = max(dot(c, GREY), 1e-3);
    vec3 there = c * mix(vec3(1.0), pow(light, vec3(0.75 - 0.5 * much * (1.0 - near))), smoothstep(0.55, 1.0, white));
    there = mix(there, high * (dot(there, GREY) / max(dot(high, GREY), 0.05)), 0.7 * much * (1.0 - near) * smoothstep(0.82, 1.0, white));
    // nothing is brighter there than `most`; what is much darker stays as it is
    float most = mix(mix(0.72, 0.44, much), 0.98, near);
    return mix(day, there * pow(1.0 + pow(y / most, 6.0), -1.0 / 6.0), low * glow.w);
}

// Noise of half a level: it hides the steps between colours of 8 bits.
float grain(vec2 pixel) { return (fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715)))) - 0.5) / 255.0; }
