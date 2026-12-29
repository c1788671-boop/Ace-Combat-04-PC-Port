// The skin of an aircraft that was shot down, for gs.frag: torn along the cuts of ps2_wreck.c, with holes,
// soot and embers, and what is seen inside.  Lengths are metres in the aircraft's own axes: right, down, nose.
float wreck_lot(int a, int b) {
    uvec2 q = uvec2(a & 0xFFFF, b & 0xFFFF) * uvec2(1597334673u, 3812015801u);
    uint n = (q.x ^ q.y) * 1597334673u;
    return float(n >> 8) * (1.0 / 16777216.0);
}

// How far the torn edge is off the plane of the cut: as in ps2_wreck.c.
float wreck_steps(float a, int salt) {
    float cell = floor(a), f = a - cell;
    int i = int(cell);
    float wide = 0.10 + (wreck_lot(i, salt + 1) > 0.6 ? 0.6 * wreck_lot(i, salt + 2) : 0.0);
    return mix(wreck_lot(i, salt), wreck_lot(i + 1, salt), clamp((f - 1.0 + wide) / wide, 0.0, 1.0)) - 0.5;
}
float wreck_bend(float u, float v, float seed, float size) {
    float at = 0.36 * (u / size + 61.0 * seed + (v > 0.0 ? 23.0 : 0.0)), cell = floor(at), f = at - cell;
    return 1.7 * size * (mix(wreck_lot(int(cell), 19), wreck_lot(int(cell) + 1, 19), f * f * (3.0 - 2.0 * f)) - 0.5);
}
float wreck_tear(float u, float v, float seed, float size) {
    float at = u / size + 61.0 * seed + (v > 0.0 ? 23.0 : 0.0);
    return wreck_bend(u, v, seed, size) + size * (0.8 * wreck_steps(at * 1.15, 3) + 0.34 * wreck_steps(at * 4.7, 7) + 0.12 * wreck_steps(at * 15.0, 11));
}

// Smooth noise on any surface, 0..1, mostly around 0.5; its squares are turned against each other so that none is seen.
float wreck_noise(vec2 p) {
    const mat2 turn = mat2(0.80, 0.60, -0.60, 0.80);
    float n = 0.50 * sea_noise(p).x;
    p = turn * p * 2.07 + 17.0;
    n += 0.27 * sea_noise(p).x;
    p = turn * p * 2.11 + 5.0;
    n += 0.15 * sea_noise(p).x;
    return n + 0.08 * sea_noise(turn * p * 2.03 + 9.0).x;
}

// How much this place of the skin faces to the side, up or down, and ahead or back; together 1 long.
vec3 wreck_faces = vec3(0.0, 1.0, 0.0);

// The same on the skin: laid on from where it faces, or it would be drawn out into rings around a thick body.
// per: cells in a metre, across the flow and along it.
float wreck_skin(vec3 m, vec2 per, float other) {
    float n = 0.5;
    if (wreck_faces.x > 0.0) n += wreck_faces.x * (wreck_noise(vec2(m.y + 31.0, m.z) * per + other) - 0.5);
    if (wreck_faces.y > 0.0) n += wreck_faces.y * (wreck_noise(m.xz * per + other) - 0.5);
    if (wreck_faces.z > 0.0) n += wreck_faces.z * (wreck_noise(vec2(m.x, m.y + 57.0) * per + other) - 0.5);
    return n;
}

// What splinters did, a chance for each cell.  at: a place on the skin, much: 0..1.  How far it is outside of a
// small hole, in cells, and whether something glows there.
vec2 wreck_pits(vec2 at, float much) {
    vec2 best = vec2(9.0, 0.0);
    ivec2 first = ivec2(floor(at - 0.5));
    for (int i = 0; i < 4; i++) {
        ivec2 c = first + ivec2(i & 1, i >> 1);
        float a = wreck_lot(c.x, c.y);
        vec2 o = at - vec2(c) - 0.5 - 0.55 * (vec2(wreck_lot(c.x + 311, c.y), wreck_lot(c.x, c.y + 177)) - 0.5);
        if (a < 0.5 * much) {
            float r = wreck_lot(c.x + 57, c.y + 91);
            best.x = min(best.x, length(o) - (0.06 + 0.15 * r * r) * (0.15 + 1.1 * sea_noise(o * 7.0 + vec2(c)).x + 0.8 * sea_noise(o * 17.0 + vec2(c.yx)).x));
        } else if (a > 1.0 - 0.45 * much) best.y = max(best.y, 1.0 - smoothstep(0.02, 0.05, length(o)));
    }
    return best;
}

// c: the game's colour and the alpha of the texture, paint: the texture's colour.
vec4 wreck(vec4 c, vec3 paint) {
    uint code = v_round_uv, kind = code >> 20 & 7u;
    int piece = int(code & 63u), plane = piece / 8;
    vec3 p = vec3((gl_FragCoord.xy / pc.scale - sea.w_lens.zw) * sea.w_lens.xy, 1.0) / nearness(gl_FragCoord.z), eye = -normalize(p);
    vec3 m = vec3(dot(sea.w_piece[3 * piece], vec4(p, 1.0)), dot(sea.w_piece[3 * piece + 1], vec4(p, 1.0)), dot(sea.w_piece[3 * piece + 2], vec4(p, 1.0)));
    vec4 state = sea.w_state[piece];
    vec3 normal = normalize(v_craft.xyz + vec3(0.0, 0.0, -1e-5));
    float own = float(code >> 23 & 63u), edge = 9.0, edge_heat = 0.0, burnt = 0.0, heat = 0.0, size = 0.5, close = 9.0;
    vec3 facing = normalize(abs(vec3(dot(sea.w_piece[3 * piece].xyz, normal), dot(sea.w_piece[3 * piece + 1].xyz, normal), dot(sea.w_piece[3 * piece + 2].xyz, normal))));
    if (kind == 4u) {           // a shard has only its place in the texture
        vec2 at = v_stq.xy / max(v_stq.z, 1e-9) * pc.tex_size * 0.05;
        m = vec3(at.x + 3.7 * own, own, at.y);
        facing = vec3(0.0, 1.0, 0.0);
    }
    wreck_faces = normalize(max(facing - 0.5, 0.0));
    vec2 on = facing.y > max(facing.x, facing.z) ? m.xz : facing.x > facing.z ? m.yz + 40.0 : m.xy + 80.0;      // a place on the skin
    float mid = wreck_skin(m, vec2(2.1), 7.0), fine = wreck_skin(m, vec2(9.0), 3.0);

    if (kind != 4u) for (int i = 0; i < 7; i++) {           // how close every tear is, also where nothing is torn off
        vec4 n = sea.w_cut[21 * plane + 3 * i], u = sea.w_cut[21 * plane + 3 * i + 1], x = sea.w_cut[21 * plane + 3 * i + 2];
        if (u.w <= 0.0) break;
        size = u.w;
        if (x.z < 0.0) continue;
        float s = dot(n.xyz, m) - n.w;
        if (abs(s) < 6.0 * u.w) s -= wreck_bend(dot(u.xyz, m), dot(cross(n.xyz, u.xyz), m) - x.x, x.y, u.w);
        s = abs(s) / u.w;
        close = min(close, s);
        if (s < 4.6) burnt = max(burnt, 1.0 - smoothstep(0.5, 3.4, s + 2.4 * (wreck_skin(m, vec2(0.8 / u.w), 0.0) - 0.5)));
        heat = max(heat, x.z * (1.0 - smoothstep(0.3, 2.2, s)));
    }
    float glows = 0.0;
    if (kind < 2u) {
        for (int i = 0; i < 2; i++) {           // what is on the other side of a tear belongs to another piece
            int which = int(code >> (6 + 7 * i) & 63u) - 1;
            if (which < 0) continue;
            vec4 n = sea.w_cut[3 * which], u = sea.w_cut[3 * which + 1], x = sea.w_cut[3 * which + 2];
            float s = dot(n.xyz, m) - n.w - wreck_tear(dot(u.xyz, m), dot(cross(n.xyz, u.xyz), m) - x.x, x.y, u.w);
            if ((code >> (12 + 7 * i) & 1u) == 0u) s = -s;
            s -= 0.02 * u.w;
            if (s < 0.0) discard;
            if (s < edge) { edge = s; edge_heat = x.z; }
        }
        for (int i = 0; i < 12; i++) {
            vec4 h = sea.w_hole[12 * plane + i];
            if (h.w <= 0.0) break;
            vec3 o = m - h.xyz;
            float d = length(o);
            if (d > 3.0 * h.w + 0.3) continue;
            float s = d - h.w * (0.15 + 1.55 * wreck_noise(vec2(o.x + 0.7 * o.y, o.z + 0.33 * o.y) / h.w * 1.25 + h.xz));
            if (s < 0.0) discard;
            if (s < edge) { edge = s; edge_heat = 0.55 * exp(-state.x / 3.5); }
            burnt = max(burnt, 1.0 - smoothstep(0.0, 1.4 * h.w + 0.08, s));
        }
        // many small ones around the tears, straight through the wing
        float cell = 0.40 * sqrt(2.0 * size), much = 0.07 + 0.93 * (1.0 - smoothstep(1.0, 6.5, close));
        vec2 pits = wreck_pits(on / cell, much * min(1.4 * state.y, 1.0));
        pits.x *= cell;
        if (pits.x < 0.0) discard;
        if (pits.x < edge) { edge = pits.x; edge_heat = 0.5 * exp(-state.x / 2.5); }
        burnt = max(burnt, 0.9 - smoothstep(0.0, 0.16 * cell, pits.x));
        glows = pits.y * exp(-state.x / 5.0);
    }
    // soot lies in streaks along the flow, thick where it burned
    float patches = wreck_skin(m, vec2(0.55), state.z), streaks = wreck_skin(m, vec2(3.6, 0.42), state.z);
    float soot = state.y * clamp(0.78 + 0.75 * (streaks - 0.46) + 1.5 * (patches - 0.46), 0.25, 1.0);
    soot = clamp(max(soot, burnt * (0.62 + 0.75 * mid)), 0.0, 1.0);
    float gloss = 0.35, dim = 1.0;
    vec3 glow = vec3(0.0), clean;
    if (kind == 0u || kind == 4u) {
        paint = clean = with_sheen(paint);
        if (kind == 4u) soot = clamp(0.30 + 1.3 * (mid + 0.25 * fract(own * 0.37) - 0.45), 0.0, 1.0);
        paint *= mix(vec3(1.0), vec3(0.050, 0.047, 0.046), soot);
        gloss = mix(0.35, 0.10, soot);
        float rim = (1.0 - smoothstep(0.010, 0.022 + 0.050 * fine, edge)) * smoothstep(0.38, 0.55, sea_noise(on * 13.0 + 21.0).x) * (0.5 + 0.5 * mid);      // skin that is bent open shows its metal
        paint = mix(paint, vec3(0.74, 0.73, 0.70) * (0.35 + 1.1 * fine), 0.9 * rim);
        gloss = mix(gloss, 1.0, rim);
    } else {
        float bright = 1.0;
        if (kind == 1u) {                       // the inside of the skin: primer, frames and stringers
            vec2 grid = abs(fract(vec2(m.z / 0.62, (m.x + 0.8 * m.y) / 0.34)) - 0.5);
            float rib = max(1.0 - smoothstep(0.03, 0.05, 0.5 - grid.x), 0.7 * (1.0 - smoothstep(0.04, 0.07, 0.5 - grid.y)));
            paint = mix(vec3(0.085, 0.095, 0.075), vec3(0.24, 0.25, 0.21), rib);
            dim = 0.45;
        } else if (kind == 3u) {                // a rib: thin sheet with round holes in it
            vec2 at = vec2(m.z, m.x + 0.9 * m.y) / (0.62 * size);
            vec2 q = fract(at) - 0.5;
            float hole = length(q);
            bright = smoothstep(0.24, 0.27, hole) * (1.0 + 0.9 * (1.0 - smoothstep(0.28, 0.33, hole)));
            paint = vec3(0.15, 0.155, 0.13) * bright;
            dim = 0.5;
        } else paint = vec3(0.25, 0.245, 0.24) * (0.6 + 0.7 * fract(own * 0.31));
        clean = paint;
        soot = clamp(0.35 + 0.9 * (mid - 0.3) + 0.25 * burnt, 0.0, 1.0);
        paint *= mix(1.0, 0.16, soot);
        gloss = kind == 2u ? 0.45 * (1.0 - soot) + 0.08 : 0.08;
        c.a = 1.0;                              // it has no texture whose holes count
    }
    // embers along the edges and in the soot, and the light of the fire
    float flicker = 0.6 + 0.4 * sin(31.0 * state.x + 40.0 * patches + 9.0 * mid);
    float hot = edge_heat * exp(-edge / (0.03 + 0.06 * mid)) * smoothstep(0.36, 0.58, mid);
    float spots = smoothstep(0.58, 0.70, wreck_noise(on * 11.0 + 11.0)) * smoothstep(0.42, 0.56, mid);
    hot = max(hot, spots * max(heat, burnt * exp(-state.x / 4.0)) * step(0.35, soot));
    hot = max(hot, 1.2 * glows);
    if (kind >= 1u && kind <= 3u) hot = max(hot, heat * smoothstep(0.42, 0.66, mid) * (kind == 2u ? 0.7 : 0.45));
    glow += mix(vec3(0.70, 0.10, 0.012), vec3(1.25, 0.42, 0.07), hot) * hot * flicker;
    vec3 fire = vec3(1.35, 0.55, 0.16) * (heat * (0.35 + 0.35 * flicker) + 1.6 * state.w);

    vec3 col;
    if (v_craft.w > 0.0) {
        float sun = dot(normal, sea.sun.xyz), up = dot(normal, sea.up.xyz), see = max(dot(normal, eye), 0.0);
        float lit = sun > 0.0 ? smoothstep(0.0, 0.12, sun) * craft_sun(p, normal, sun) : 0.0;
        vec3 light = (sea.sunlight.rgb * max(sun, 0.0) * lit + mix(sea.below.rgb, sea.above.rgb, 0.5 + 0.5 * up)) * dim + fire;
        float at = max(dot(normal, normalize(sea.sun.xyz + eye)), 0.0), rim = pow(1.0 - see, 4.0);
        float rough = mix(0.62, 0.34, min(gloss, 1.0)), a2 = pow(rough, 4.0), spot = a2 / (at * at * (a2 - 1.0) + 1.0);
        vec3 shine = sea.sunlight.rgb * lit * gloss * (0.9 * spot * spot + 0.30 * pow(at, 10.0)) * (0.8 + 1.2 * rim);
        float mirror = dot(reflect(-eye, normal), sea.up.xyz), soft = 0.05 + 0.4 * rough;
        vec3 around = mix(sea.c_ground.rgb, mix(sea.c_line.rgb, sea.c_sky.rgb, smoothstep(0.0, 0.7, mirror)), smoothstep(-soft, soft, mirror));
        col = mix(before_light(paint * light, dot(clean * light, LUMA)), around, min(gloss * (0.14 + 0.55 * rim), 0.75) * dim) + shine;
        col = mix(col, 1.0 - 0.2 * exp(-(col - 0.8) / 0.2), step(0.8, col));
    } else col = paint * (v_color.rgb * dim + fire);
    return vec4(col + glow, c.a);
}
