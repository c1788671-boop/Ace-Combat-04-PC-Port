// Contact shadows, for contact.frag and light.frag.
const float SHADOW = 0.8;

float hash(vec2 p) { return fract(52.9829189 * fract(dot(p, vec2(0.06711056, 0.00583715)))); }

// What looks at places around a pixel spreads 48 of them over a block of four pixels, 12 for each, and then
// takes the mean of the block: 12 alone would leave a grain on bright ground.  Place number i of this pixel,
// as an angle and the share of the round area that is further in:
vec2 one_of_48(int i) {
    ivec2 p = ivec2(gl_FragCoord.xy);
    float n = float(4 * i + (p.x & 1) + 2 * (p.y & 1));
    return vec2(hash(vec2(p >> 1)) * 6.2831853 + n * 2.3999632, (n + 0.5) / 48.0);
}

float of_four(float f) {        // the mean of the block; not inside a condition
    ivec2 p = ivec2(gl_FragCoord.xy) & 1;
    f += (0.5 - float(p.x)) * dFdxFine(f);
    return f + (0.5 - float(p.y)) * dFdyFine(f);
}

// How much of the light from around is blocked, 0 to 1.  A flat surface is a
// straight line in 1/distance, so two opposite neighbours that average nearer
// than the middle mean a corner or crease.  The houses of a town are small: of them only what is within 5 metres
// counts, or far away they would be a grain on each other.
float contact(vec2 uv, float q, bool house) {
    vec2 size = vec2(textureSize(depth, 0));
    float height = size.y * pc.area.y, sum = 0.0;
    for (int i = 0; i < 12; i++) {
        vec2 place = one_of_48(i);
        float r = 0.045 * sqrt(place.y), a = place.x;
        vec2 step = vec2(cos(a) / pc.area.z, sin(a)) * r * height / size;
        vec2 u0 = uv + step, u1 = uv - step;
        if (any(greaterThan(max(u0, u1), pc.area.xy)) || any(lessThan(min(u0, u1), vec2(pc.left, 0.0)))) continue;
        float z0 = textureLod(depth, u0, 0.0).r, z1 = textureLod(depth, u1, 0.0).r;
        if (min(z0, z1) <= SKY || is_tree(z0) || is_tree(z1)) continue;     // open sky blocks nothing, and trees have shadows of their own (ground.glsl)
        if (r > 5.0 * 4.92 * q && (house || is_house(z0) || is_house(z1))) continue;
        float q0 = nearness(z0), q1 = nearness(z1);
        float bend = (0.5 * (q0 + q1) - q) / (q * r);
        float jump = max(q0, q1) / q - 1.0;                       // something else in front, not a crease
        sum += smoothstep(0.03, 0.7, bend) * (1.0 - smoothstep(2.0 * r, 6.0 * r, jump));
    }
    return sum / 12.0;
}

// What is left of the light at a place with this stored depth, before of_four.
float contact_shade(vec2 uv, float z) { return is_tree(z) ? 1.0 : 1.0 - SHADOW * (1.0 - fog_at(z)) * contact(uv, nearness(z), is_house(z)); }
