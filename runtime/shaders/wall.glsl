// Buildings from close by, included by gs.frag.  One dot of their pictures is as wide as a door, or a whole house front, and from close by
// it is a blur.  Here each is a square with sharp edges; dark ones between bright ones are windows, with panes and frames, and the rest is
// concrete: slabs with joints between them, stains, and pores.  All of it is counted in dots, so it stays on a ship that sails.
// The houses of a mission share one large picture, and nobody shoots at them.  What is a target has a small one of its own: hangars, ships, cranes, guns,
// towers of girders.  There squares would be stairs, and windows wrong: what is painted on it gets sharp outlines of its own shape, and the plates and the stains.

// One dot of the picture, with nothing between it and the next.  A picture from a texture pack has `finer` of them for one of the game's.
vec3 wall_dot(ivec2 p, int finer) {
    ivec2 size = textureSize(tex, 0);
    p = ivec2(wrap_up(p.x, pc.flags.z & 3u, int(pc.clamp_uv.x), int(pc.clamp_uv.y), int(pc.tex_size.x), finer),
              wrap_up(p.y, (pc.flags.z >> 2) & 3u, int(pc.clamp_uv.z), int(pc.clamp_uv.w), int(pc.tex_size.y), finer));
    return texelFetch(tex, ((p % size) + size) % size, 0).rgb;
}

// A line where `a` is a whole number, 1 on it.  metres: from one to the next, half as wide as the line: `line`; pixel: how many it covers in that
// direction.  What is finer than a pixel gets paler instead.
float line_at(float a, float metres, float line, float pixel) {
    float off = abs(fract(a + 0.5) - 0.5) * metres;
    return clamp((line - off) / pixel + 0.5, 0.0, 1.0) * min(2.0 * line / pixel, 1.0);
}
float any_wall(ivec2 i) { return fract(sin(dot(vec2(i & 1023), vec2(12.9898, 78.233))) * 43758.5453); }

// The dot of a house front at `at`, i, as a square, or as a window.  soft: the picture as it is; in_it: where in the dot, dots, pixel: how many of them,
// and how many metres, a pixel covers; size: metres it has, lies: its picture is turned; upright: 0 for a roof.
vec3 house_front(vec3 soft, ivec2 i, vec2 in_it, vec2 dots, vec2 pixel, vec2 size, bool lies, float upright, int finer) {
    vec3 own = wall_dot(i, finer);
    vec2 beside = clamp((abs(in_it - 0.5) - 0.5) / clamp(1.5 * dots, 0.004, 1.0) + 1.0, 0.0, 1.0) * 0.5;       // a pixel on the edge has something of both
    ivec2 to = ivec2(in_it.x < 0.5 ? -1 : 1, in_it.y < 0.5 ? -1 : 1);
    vec3 sharp = mix(mix(own, wall_dot(i + ivec2(to.x, 0), finer), beside.x), mix(wall_dot(i + ivec2(0, to.y), finer), wall_dot(i + to, finer), beside.x), beside.y);
    // a window is darker than what is to both sides of it, or above and below, no farther than two dots away; there are none in a roof
    float y = max(dot(own, LUMA), 0.004);
    vec4 around;
    for (int k = 0; k < 4; k++) {
        ivec2 way = k == 0 ? ivec2(-1, 0) : k == 1 ? ivec2(1, 0) : k == 2 ? ivec2(0, -1) : ivec2(0, 1);
        around[k] = max(dot(wall_dot(i + way, finer), LUMA), dot(wall_dot(i + 2 * way, finer), LUMA));
    }
    float walls = max(min(around.x, around.y), min(around.z, around.w)), window = upright * smoothstep(0.08, 0.26, 1.0 - y / max(walls, 0.004));
    // what differs only a little goes over into each other as before, or a wall in the shade would look like a quilt
    vec3 c = mix(soft, sharp, max(window, smoothstep(0.06, 0.20, length(sharp - soft) / max(length(sharp + soft), 0.05))));
    // panes of some 1.3 by 1.7 metres, no two alike, some with a blind; from far away a window is all alike, or it would glitter
    vec2 pane = max(floor(size / (lies ? vec2(1.73, 1.31) : vec2(1.31, 1.73)) + 0.5), 1.0), a = in_it * pane, metres = size / pane;
    window *= smoothstep(3.0, 9.0, min(metres.x / pixel.x, metres.y / pixel.y));
    if (window <= 0.0) return c;
    float any = any_wall(i * ivec2(pane) + ivec2(floor(a))), up = lies ? fract(a.x) : fract(a.y), frame = max(line_at(a.x, metres.x, 0.045, pixel.x), line_at(a.y, metres.y, 0.045, pixel.y));
    vec3 glass = c * (0.75 + 0.45 * any) * (1.18 - 0.36 * up) + (any > 0.91 ? 0.22 * walls : 0.0);
    return mix(c, mix(glass, mix(c, vec3(walls), 0.45), frame), window);
}

// The picture with sharp outlines that follow what is in it, not the rows of its dots: what is darker than the middle between the darkest and the brightest
// around it becomes the one, the rest the other.  soft: the picture as it is; at: where in it; dots: how many of them a pixel covers.
vec3 outlined(vec3 soft, vec2 at, vec2 dots, int finer) {
    vec2 p = floor(at + 0.5), f = at - p;
    f = 0.5 * sign(f) * pow(2.0 * abs(f), vec2(1.6));       // or every corner would be round
    mat3x2 part = mat3x2(0.5 * (0.5 - f) * (0.5 - f), 0.75 - f * f, 0.5 * (0.5 + f) * (0.5 + f));
    vec4 all[9], low = vec4(0.0), high = vec4(0.0);
    vec2 sum = vec2(0.0), of = vec2(0.0);
    for (int k = 0; k < 9; k++) {
        vec3 c = wall_dot(ivec2(p) + ivec2(k % 3 - 1, k / 3 - 1), finer);
        all[k] = vec4(c, dot(c, LUMA));
        sum += part[k % 3].x * part[k / 3].y * vec2(all[k].w, all[k].w * all[k].w);
    }
    // the darkest and the brightest count by how far they are from the mean, and by how near they are: so neither changes at once from dot to dot
    float uneven = sqrt(max(sum.y - sum.x * sum.x, 1e-8));
    for (int k = 0; k < 9; k++) {
        float w = part[k % 3].x * part[k / 3].y, e = exp(1.5 * clamp((all[k].w - sum.x) / uneven, -2.5, 2.5));
        low += w / e * all[k];
        high += w * e * all[k];
        of += w * vec2(1.0 / e, e);
    }
    low /= of.x;
    high /= of.y;
    float apart = high.w - low.w, edge = max(0.12, 0.75 * max(dots.x, dots.y));
    vec3 sharp = mix(low.rgb, high.rgb, smoothstep(0.5 - edge, 0.5 + edge, (sum.x - low.w) / max(apart, 0.001)));
    return mix(soft, sharp, 0.6 * smoothstep(0.08, 0.20, apart / max(high.w + low.w, 0.04)));       // all of it would look cut out of paper
}

// t: the picture as it is; tc: where in it, dx, dy: dots to the next pixel right and down; finer: as in wall_dot.
vec4 wall(vec4 t, vec2 tc, vec2 dx, vec2 dy, int finer) {
    vec3 p = out_there(look(gl_FragCoord.xy / pc.scale) / (4.92 * nearness(gl_FragCoord.z))), px = dFdx(p), py = dFdy(p);
    vec2 at = finer > 1 ? (tc + 0.5) * float(finer) - 0.5 : tc;
    dx *= float(finer);
    dy *= float(finer);
    // how wide a dot is, and how high, metres
    float area = dx.x * dy.y - dx.y * dy.x, foot = max(length(dx), length(dy));
    if (abs(area) < 1e-12 || foot > 0.45) return t;
    vec3 across = (px * dy.y - py * dx.y) / area, down = (py * dx.x - px * dy.x) / area;
    vec2 size = vec2(length(across), length(down));
    float much = smoothstep(0.25, 0.40, min(size.x, size.y)) * (1.0 - smoothstep(0.20, 0.45, foot)) * sea.l_place.w;
    if (much <= 0.0) return t;
    vec2 dots = vec2(length(vec2(dx.x, dy.x)), length(vec2(dx.y, dy.y))), pixel = dots * size;         // it covers: dots of the picture, and metres
    bool lies = abs(across.z) > abs(down.z);                // the picture is turned
    vec3 c = t.rgb;
    float lying = abs(normalize(cross(px, py)).z);          // 1: level ground.  What is painted there are soft shadows, and they stay so
    if (KIND != 0u && lying < 0.99) c = mix(outlined(c, at, dots, finer), c, smoothstep(0.96, 0.99, lying));
    float house = KIND == 0u ? 1.0 - smoothstep(0.05, 0.10, greenness(c)) : 0.0;        // nor is a camouflage net one
    if (house > 0.0) {
        ivec2 i = ivec2(floor(at + 0.5));
        c = mix(c, house_front(c, i, at + 0.5 - vec2(i), dots, pixel, size, lies, smoothstep(0.75, 0.50, lying), finer), house);
    }
    // slabs of some 3 metres, a whole number of dots or a part of one, no two alike
    vec2 slab = mix(1.0 / max(floor(3.1 / size + 0.5), 1.0), max(floor(size / 3.1 + 0.5), 1.0), greaterThan(size, vec2(3.1))), b = (at + 0.5) * slab, reach = size / slab;
    float joint = max(line_at(b.x, reach.x, 0.012, pixel.x), line_at(b.y, reach.y, 0.012, pixel.y)), shade = 0.05 * (any_wall(ivec2(floor(b)) + 77) - 0.5);
    // stains, and streaks that the rain has left.  About as many metres as dots: to a half or the double of it, for that is the same for the whole wall
    vec2 metre = exp2(floor(log2(size) + 0.5)), far = (at + 0.5) * metre;
    float fine = 1.0 - smoothstep(0.15, 0.40, max(pixel.x, pixel.y));
    if (fine > 0.0) shade += fine * 0.11 * (sea_noise(0.45 * far).x + sea_noise(far * (lies ? vec2(0.25, 2.1) : vec2(2.1, 0.25)) + 9.3).x - 1.0);
    float pores = 2.0 * textureGrad(close_by, vec3(far / SQUARE, PAVING), dx * metre / SQUARE, dy * metre / SQUARE).z - 1.0;
    c *= (1.0 + shade + (KIND == 0u ? 0.8 : 0.5) * pores) * (1.0 - 0.30 * joint);
    return vec4(mix(t.rgb, c, much), t.a);
}
