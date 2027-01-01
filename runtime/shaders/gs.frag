#version 450
#extension GL_GOOGLE_include_directive : require
// What is drawn, and what is done with it.  These are constants in every program that is made from this file, so that each has only the
// parts it needs: a program that holds all of them is slower for everything that is drawn with it, also where it skips most.
layout(constant_id = 0) const uint KIND = 0u;       // 1: ground tile, whose half-transparent parts are sea; 2: dark smoke, 3: trail,
                    // 4: fire, with the direction to the sun in fogcol and the scene's depth in dsttex;
                    // 5, 6: aircraft, with the shadow map in dsttex; 5: its alpha is how much it shines;
                    // fogcol.w: 0 for its glass; 7: the sky, the sun's halo; 8: an aircraft that was shot down;
                    // 9: a caption, fogcol.x: how dark its edge is, .y: that it is soft; 10: a strip of a film; 11: the frame around an enemy, with the
                    // scene's depth in dsttex
layout(constant_id = 1) const bool HAZY = false;    // it stands in the light and the haze of the scene
layout(constant_id = 2) const bool PAST = false;    // it is seen through the clouds, which are in the picture already
layout(constant_id = 3) const bool WALLS = false;   // from close by it has more to show than its picture, see wall.glsl

layout(location = 0) in vec4 v_color;
layout(location = 1) in vec3 v_stq;
layout(location = 2) in float v_fog;
layout(location = 3) flat in uint v_round_uv;
layout(location = 4) flat in uvec2 v_clamp;
layout(location = 5) in vec4 v_craft;
layout(location = 6) flat in vec2 v_corner;

layout(location = 0, index = 0) out vec4 out_color;
layout(location = 0, index = 1) out vec4 out_blend;
#ifdef TOWN     // gs_town.frag.spv, for the ground close by where houses stand (ground.glsl): they are nearer than it, and hide what is behind them
layout(depth_greater) out float gl_FragDepth;
#endif

layout(set = 0, binding = 0) uniform sampler2D tex;
layout(set = 1, binding = 0) uniform sampler2D dsttex;
layout(set = 3, binding = 0) uniform sampler2D clutrt;   // render target holding a CLUT, a palette, the next
                                                         // mip level, or how far one sees into the clouds
layout(set = 4, binding = 0) uniform sampler2D clouds;
layout(set = 5, binding = 0) uniform sampler2D grown;   // of a picture of the ground: what grow.frag has made of it

layout(push_constant) uniform PC {
    vec2  inv_size;
    vec2  tex_size;
    uvec4 flags;
    vec4  fogcol;
    uvec4 clamp_uv;
    vec2  img_size;
    float scale;
    float point_size;
    float tex_scale;
    uint  clut_xy;
    uint  mip;      // per-pixel mip level, see ps2_vk_state.mip
} pc;

#include "sea.glsl"
#include "cloud_way.glsl"

const uint RUV_SPRITE = 1u << 29;
const uint RUV_CLAMP  = 1u << 30;
const uint RUV_MARK   = 1u << 31;       // see PS2_VK_RUV_MARK

float gs_wrap(float t, uint mode, float lo, float hi, float size, bool own) {
    if (mode == 0u) return own ? mod(t, max(size, 1.0)) : t;
    if (mode == 1u) return clamp(t, 0.0, max(size - 1.0, 0.0));
    if (mode == 2u) return clamp(t, lo, max(hi, lo));
    return float((int(floor(t)) & int(lo)) | int(hi));
}

float sprite_round(float t, uint mode, int origin, int pixel) {
    if (mode == 0u) return t + 1.0 / 1024.0;
    float halftexel = floor(t * 2.0 + 0.5) * 0.5;
    if (abs(t - halftexel) > 1.0 / 64.0) return t;
    return halftexel + ((mode == 1u || pixel == origin) ? 1.0 : -1.0) / 64.0;
}

vec4 sample_region_repeat(vec2 tc) {
    vec2 lo = floor(tc), hi = lo + 1.0, w = fract(tc);
    ivec2 a, b, size = textureSize(tex, 0);
    a.x = int(gs_wrap(lo.x, pc.flags.z & 3u, float(pc.clamp_uv.x), float(pc.clamp_uv.y), pc.tex_size.x, true));
    b.x = int(gs_wrap(hi.x, pc.flags.z & 3u, float(pc.clamp_uv.x), float(pc.clamp_uv.y), pc.tex_size.x, true));
    a.y = int(gs_wrap(lo.y, (pc.flags.z >> 2) & 3u, float(pc.clamp_uv.z), float(pc.clamp_uv.w), pc.tex_size.y, true));
    b.y = int(gs_wrap(hi.y, (pc.flags.z >> 2) & 3u, float(pc.clamp_uv.z), float(pc.clamp_uv.w), pc.tex_size.y, true));
    a = ((a % size) + size) % size;
    b = ((b % size) + size) % size;
    return mix(mix(texelFetch(tex, a, 0), texelFetch(tex, ivec2(b.x, a.y), 0), w.x),
               mix(texelFetch(tex, ivec2(a.x, b.y), 0), texelFetch(tex, b, 0), w.x), w.y);
}

// CLUT entry `e` read from the render target the GPU drew it into (CSM1, PSMCT32):
// 4-bit textures use an 8x2 block per 16 entries, 8-bit ones 16x16 with the
// GS's bit 3/4 swap.
vec4 clut_rt_entry(uint e, bool four) {
    uint cx, cy;
    if (four) { cx = e & 7u; cy = e >> 3; }
    else {
        uint p = (e & ~0x18u) | ((e & 8u) << 1) | ((e & 16u) >> 1);
        cx = p & 15u; cy = p >> 4;
    }
    int s = max(int(pc.scale + 0.5), 1);
    ivec2 at = ivec2(int(pc.clut_xy & 0xFFFFu) + int(cx), int(pc.clut_xy >> 16) + int(cy));
    return texelFetch(clutrt, at * s + s / 2, 0);
}
vec4 clut_rt_texel(ivec2 p, bool four) {
    ivec2 size = textureSize(tex, 0);
    p = ((p % size) + size) % size;
    return clut_rt_entry(uint(texelFetch(tex, p, 0).r * 255.0 + 0.5), four);
}
vec4 clut_rt_bilinear(vec2 tc, bool four) {
    vec2 lo = floor(tc), hi = lo + 1.0, w = fract(tc);
    ivec2 a, b;
    a.x = int(gs_wrap(lo.x, pc.flags.z & 3u, float(pc.clamp_uv.x), float(pc.clamp_uv.y), pc.tex_size.x, true));
    b.x = int(gs_wrap(hi.x, pc.flags.z & 3u, float(pc.clamp_uv.x), float(pc.clamp_uv.y), pc.tex_size.x, true));
    a.y = int(gs_wrap(lo.y, (pc.flags.z >> 2) & 3u, float(pc.clamp_uv.z), float(pc.clamp_uv.w), pc.tex_size.y, true));
    b.y = int(gs_wrap(hi.y, (pc.flags.z >> 2) & 3u, float(pc.clamp_uv.z), float(pc.clamp_uv.w), pc.tex_size.y, true));
    return mix(mix(clut_rt_texel(a, four), clut_rt_texel(ivec2(b.x, a.y), four), w.x),
               mix(clut_rt_texel(ivec2(a.x, b.y), four), clut_rt_texel(b, four), w.x), w.y);
}

vec4 sample_hd(sampler2D image, vec2 tc, vec2 logical_size, uvec4 bounds, int scale,
               float foot);

// The next mip level (bound as clutrt) at the same s/t, for the GS's blend
// between levels: wrap and region clamp at that level's size, filtered
// like the level the draw samples.  foot: GS texels per pixel at this draw's
// level (for a replacement's own mip chain).
vec4 sample_next_level(vec2 st, bool point, bool half_texel, float foot) {
    vec2 size = max(floor(pc.tex_size * 0.5), vec2(1.0));
    uvec4 cl = pc.clamp_uv >> 1u;
    uint mu = pc.flags.z & 3u, mv = (pc.flags.z >> 2) & 3u;
    ivec2 isz = textureSize(clutrt, 0);
    vec2 tc = st * size;
    int hd = int((pc.flags.y >> 6) & 15u);
    if (hd > 0)
        return sample_hd(clutrt, tc - (half_texel ? 0.5 : 0.0), size, cl, hd, foot * 0.5);
    if (point) {
        ivec2 p = ivec2(floor(vec2(
            gs_wrap(tc.x + 1.0 / 32.0, mu, float(cl.x), float(cl.y), size.x, true),
            gs_wrap(tc.y + 1.0 / 32.0, mv, float(cl.z), float(cl.w), size.y, true))));
        return texelFetch(clutrt, ((p % isz) + isz) % isz, 0);
    }
    if (half_texel) tc -= 0.5;
    vec2 lo = floor(tc), hi = lo + 1.0, w = tc - lo;
    ivec2 a, b;
    a.x = int(gs_wrap(lo.x, mu, float(cl.x), float(cl.y), size.x, true));
    b.x = int(gs_wrap(hi.x, mu, float(cl.x), float(cl.y), size.x, true));
    a.y = int(gs_wrap(lo.y, mv, float(cl.z), float(cl.w), size.y, true));
    b.y = int(gs_wrap(hi.y, mv, float(cl.z), float(cl.w), size.y, true));
    a = ((a % isz) + isz) % isz;
    b = ((b % isz) + isz) % isz;
    return mix(mix(texelFetch(clutrt, a, 0), texelFetch(clutrt, ivec2(b.x, a.y), 0), w.x),
               mix(texelFetch(clutrt, ivec2(a.x, b.y), 0), texelFetch(clutrt, b, 0), w.x), w.y);
}

int wrap_up(int k, uint mode, int lo, int hi, int size, int s) {
    if (mode == 0u) {
        int period = max(size, 1) * s;
        return k - period * int(floor(float(k) / float(period)));
    }
    if (mode == 1u) return clamp(k, 0, max(size, 1) * s - 1);
    if (mode == 2u) return clamp(k, lo * s, max(hi, lo) * s + s - 1);
    int g = int(floor(float(k) / float(s)));
    return ((g & lo) | hi) * s + (k - g * s);
}

// A replacement ("HD") texture, `scale` times the GS texture.  Each bilinear
// tap is wrapped in GS texel units (wrap_up), so CLAMP, REGION_CLAMP and
// REGION_REPEAT behave as on the GS while keeping the sub-texel detail; for an
// atlas window the result is then reduced into the replacement tile.
vec4 sample_hd_level(sampler2D image, vec2 tc, vec2 logical_size, uvec4 bounds,
                     int scale, int lv) {
    vec2 c = (tc + 0.5) * float(scale) - 0.5;
    ivec2 p = ivec2(floor(c)), size = textureSize(image, lv);
    vec2 w = fract(c);
    uint mu = pc.flags.z & 3u, mv = (pc.flags.z >> 2) & 3u;
    ivec2 a = ivec2(wrap_up(p.x, mu, int(bounds.x), int(bounds.y), int(logical_size.x), scale),
                    wrap_up(p.y, mv, int(bounds.z), int(bounds.w), int(logical_size.y), scale));
    ivec2 b = ivec2(wrap_up(p.x+1, mu, int(bounds.x), int(bounds.y), int(logical_size.x), scale),
                    wrap_up(p.y+1, mv, int(bounds.z), int(bounds.w), int(logical_size.y), scale));
    a = ((a % size) + size) % size;
    b = ((b % size) + size) % size;
    return mix(mix(texelFetch(image, a, lv), texelFetch(image, ivec2(b.x,a.y), lv), w.x),
               mix(texelFetch(image, ivec2(a.x,b.y), lv), texelFetch(image, b, lv), w.x), w.y);
}

// The replacement carries a mip chain: minified, it steps down its levels
// (blending between two) as far as the GS texture's own resolution, so the
// extra detail fades out with distance instead of shimmering, and a distant
// surface looks as it did on the PS2.  foot: GS texels per pixel.
vec4 sample_hd(sampler2D image, vec2 tc, vec2 logical_size, uvec4 bounds, int scale,
               float foot) {
    int top = 0;
    for (int k = scale; k > 1 && (k & 1) == 0; k >>= 1) top++;
    top = min(top, textureQueryLevels(image) - 1);
    float lod = clamp(log2(max(foot * float(scale), 1e-6)), 0.0, float(top));
    int l0 = int(lod);
    vec4 t = sample_hd_level(image, tc, logical_size, bounds, scale >> l0, l0);
    if (l0 < top && lod > float(l0))
        t = mix(t, sample_hd_level(image, tc, logical_size, bounds, scale >> (l0 + 1), l0 + 1),
                lod - float(l0));
    return t;
}

vec4 sample_region_repeat_up(vec2 tc) {
    int s = int(pc.tex_scale + 0.5);
    vec2 c = (tc + 0.5) * pc.tex_scale - 0.5;
    vec2 lo = floor(c), w = c - lo;
    ivec2 size = textureSize(tex, 0);
    uint mu = pc.flags.z & 3u, mv = (pc.flags.z >> 2) & 3u;
    int tw = int(pc.tex_size.x), th = int(pc.tex_size.y);
    int x0 = int(lo.x), y0 = int(lo.y);
    ivec2 a = ivec2(wrap_up(x0, mu, int(pc.clamp_uv.x), int(pc.clamp_uv.y), tw, s),
                    wrap_up(y0, mv, int(pc.clamp_uv.z), int(pc.clamp_uv.w), th, s));
    ivec2 b = ivec2(wrap_up(x0 + 1, mu, int(pc.clamp_uv.x), int(pc.clamp_uv.y), tw, s),
                    wrap_up(y0 + 1, mv, int(pc.clamp_uv.z), int(pc.clamp_uv.w), th, s));
    a -= size * ivec2(floor(vec2(a) / vec2(size)));
    b -= size * ivec2(floor(vec2(b) / vec2(size)));
    return mix(mix(texelFetch(tex, a, 0), texelFetch(tex, ivec2(b.x, a.y), 0), w.x),
               mix(texelFetch(tex, ivec2(a.x, b.y), 0), texelFetch(tex, b, 0), w.x), w.y);
}

// How far an anisotropic footprint may reach along a clamped axis: up to the
// edge of the clamp range, so the extra taps never wrap round to the far side
// of the texture or into the next region.
float aniso_reach(float t, uint mode, float lo, float hi, float size) {
    if (mode == 1u) { lo = 0.0; hi = max(size - 1.0, 0.0); }
    else if (mode != 2u) return 1e30;
    return 2.0 * (min(t - lo, max(hi, lo) - t) + 0.5);
}

// How thick a puff of smoke is at a place in its texture.
float puff(vec2 tc, int hd, float foot) {
    if (hd > 0) return sample_hd(tex, tc, pc.tex_size, pc.clamp_uv, hd, foot).a;
    return textureLod(tex, (clamp(tc, vec2(0.0), pc.tex_size - 1.0) + 0.5) / pc.img_size, 0.0).a;
}

// Smoke and fire with volume.  c: the game's colour, tc: place in the texture, dx, dy: texels to
// the next pixel right and down.
vec4 effect(vec4 c, vec2 tc, vec2 dx, vec2 dy, int hd) {
    float texels = max(max(length(dx), length(dy)), 1e-4);
    // finer billows than the texture has, fixed to the puff
    vec2 at = tc * 0.22 + v_color.a * 3.0;
    float fold = 0.55 * sea_noise(at).x + 0.3 * sea_noise(at * 2.3 + 7.0).x + 0.15 * sea_noise(at * 5.1 + 3.0).x;
    // no hard line where it meets a wing or the ground: it thins out over a third of its size
    float here = 1.0 / nearness(gl_FragCoord.z), behind = 1.0 / nearness(max(texelFetch(dsttex, ivec2(gl_FragCoord.xy), 0).r, 0.0));
    float size = 20.0 / texels / (533.0 * pc.scale) * here;
    float a = c.a * smoothstep(0.0, 1.0, (behind - here) / max(size, 1e-3));
    if (KIND == 4u) {
        // a hot core and a cooler rim
        float heat = clamp(c.a * (0.45 + 0.75 * fold) * max(c.r, max(c.g, c.b)), 0.0, 1.0);
        vec3 glow = mix(vec3(0.80, 0.16, 0.03), vec3(1.0, 0.40, 0.09), smoothstep(0.0, 0.45, heat));
        glow = mix(glow, vec3(1.0, 0.66, 0.26), smoothstep(0.3, 0.8, heat));
        glow = mix(glow, vec3(1.0, 0.92, 0.70), smoothstep(0.65, 1.05, heat));
        return vec4(glow, min(a * (0.65 + 0.7 * fold), 1.0));
    }
    float step = 3.0 / texels, thick = puff(tc, hd, texels);
    vec2 lean = vec2(puff(tc - dx * step, hd, texels) - puff(tc + dx * step, hd, texels),
                     puff(tc - dy * step, hd, texels) - puff(tc + dy * step, hd, texels));
    lean = lean * 1.6 + (fold - 0.5) * 0.35;
    vec3 normal = normalize(vec3(lean, -max(0.35, 1.0 - dot(lean, lean))));     // towards the camera
    float sun = 0.5 + 0.5 * dot(normal, pc.fogcol.xyz), light = sun * sqrt(sun) * (0.8 + 0.4 * fold);
    vec3 col = KIND == 2u ? mix(vec3(0.045, 0.04, 0.045), vec3(0.60, 0.56, 0.55), light * light)
                              : c.rgb * mix(0.80, 1.20, light);
    a = clamp(a * (1.0 + (fold - 0.5) * 1.1 * (1.0 - a)), 0.0, 1.0);
    return vec4(col, a);
}

// How much sun the clouds leave an aircraft: not as little as the ground, and without the fine tears in their shadow, which
// would flicker at its speed.
float craft_shade(vec3 p) { return 0.42 + 0.58 * past_clouds(out_there(p / 4.92), 60.0); }

// How much sun reaches a place on an aircraft, 0 to 1.
float craft_sun(vec3 p, vec3 normal, float facing) {
    float open = craft_shade(p);
    if (sea.up.w == 0.0) return open;
    float texel = 1.0 / (sea.sun.w * float(textureSize(dsttex, 0).x)), slant = 1.0 - facing;
    p += normal * (0.35 + 3.0 * texel * slant);
    vec4 q = vec4(p, 1.0);
    vec3 at = vec3(dot(sea.map[0], q), dot(sea.map[1], q), dot(sea.map[2], q));
    if (any(lessThan(at, vec3(0.0))) || any(greaterThan(at, vec3(1.0)))) return open;
    float turn = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2831853;
    float wide = max(0.45 * sea.sun.w, 1.5 / float(textureSize(dsttex, 0).x)), sum = 0.0;
    float slack = 0.25 * length(sea.map[2].xyz);
    for (int i = 0; i < 12; i++) {
        float a = turn + float(i) * 2.3999632;
        vec2 uv = at.xy + vec2(cos(a), sin(a)) * wide * sqrt((float(i) + 0.5) / 12.0);
        vec2 part = fract(uv * vec2(textureSize(dsttex, 0)) - 0.5);
        vec4 free = step(textureGather(dsttex, uv), vec4(at.z + slack));    // the four around it, blended
        sum += mix(mix(free.w, free.z, part.x), mix(free.x, free.y, part.x), part.y);
    }
    return open * sum / 12.0;
}

const vec3 LUMA = vec3(0.2126, 0.7152, 0.0722);

// The game draws aircraft twice, the second time with a shine all over them.  What is dark owes much of its look to that,
// and by day, in a picture with more contrast than the game's, it would be lost in front of the sea without.  Half of the
// shine has the colour of the paint.  What is black, like the inside of a nozzle, stays black.
vec3 with_sheen(vec3 paint) {
    float y = dot(paint, LUMA);
    return sqrt(paint * paint + 0.045 * sea.l_tone.x * smoothstep(0.02, 0.08, y) * (0.5 + 0.5 * paint / max(y, 0.02)));
}

// light.frag will deepen what is dark, and all colours; but paint is to look as it was mixed, so it gets that much more
// before.  bright: how bright it is where nothing burned on it.
vec3 before_light(vec3 c, float bright) {
    bright = min(bright, 0.5);
    return mix(vec3(dot(c, LUMA)), c, 1.0 / (1.0 + sea.l_tone.y)) / mix(1.0, bright * (3.0 - 2.0 * bright), 1.5 * sea.l_tone.x);
}

// An aircraft in the light of the sun, the sky and the ground.  c: the game's colour, paint: the texture's.
vec4 craft(vec4 c, vec3 paint) {
    bool glass = pc.fogcol.w == 0.0;
    vec3 p = vec3((gl_FragCoord.xy / pc.scale - sea.lens.zw) * sea.lens.xy, 1.0) / nearness(gl_FragCoord.z), eye = -normalize(p);
    vec3 normal = normalize(v_craft.xyz + vec3(0.0, 0.0, -1e-5));
    if (KIND == 5u && !glass) {     // seams and rivets lie a little deeper than the skin
        vec3 px = dFdx(p), py = dFdy(p), rx = cross(py, normal), ry = cross(normal, px);
        float size = dot(px, rx), deep = 0.035 * min(c.a, 0.6);
        vec3 lean = (dFdx(deep) * rx + dFdy(deep) * ry) * sign(size) / max(abs(size), 1e-9);
        normal = normalize(normal - lean * min(1.0, 0.35 / max(length(lean), 1e-6)));
    }
    float sun = dot(normal, sea.sun.xyz), up = dot(normal, sea.up.xyz), see = max(dot(normal, eye), 0.0);
    float clear = glass ? 1.0 - smoothstep(0.5, 0.95, c.a) : 0.0;
    float gloss = mix(KIND == 5u ? min(c.a, 1.3) : 0.35, 1.3, clear);
    float lit = sun > 0.0 ? smoothstep(0.0, 0.12, sun) * craft_sun(p, normal, sun) : 0.0;
    vec3 light = sea.sunlight.rgb * max(sun, 0.0) * lit + mix(sea.below.rgb, sea.above.rgb, 0.5 + 0.5 * up);
    if (KIND == 5u && !glass) paint *= 0.80 + 0.20 * smoothstep(0.12, 0.46, c.a);     // dirt and panel lines, which shine less
    if (!glass) paint = with_sheen(paint);
    vec3 col = before_light(paint * light, dot(paint * light, LUMA));
    // the sun in the paint: a small bright spot in a wide sheen
    float at = max(dot(normal, normalize(sea.sun.xyz + eye)), 0.0), edge = pow(1.0 - see, 4.0);
    float rough = mix(mix(0.62, 0.34, min(gloss, 1.0)), 0.2, clear), a2 = pow(rough, 4.0), spot = a2 / (at * at * (a2 - 1.0) + 1.0);
    vec3 shine = sea.sunlight.rgb * lit * gloss * (0.9 * spot * spot + 0.30 * pow(at, 10.0)) * (0.8 + 1.2 * edge);
    // and the sky and the ground around it
    float mirror = dot(reflect(-eye, normal), sea.up.xyz), soft = 0.05 + 0.4 * rough;
    vec3 around = mix(sea.c_ground.rgb, mix(sea.c_line.rgb, sea.c_sky.rgb, smoothstep(0.0, 0.7, mirror)), smoothstep(-soft, soft, mirror));
    float much = min(gloss * (0.14 + 0.55 * edge), 0.75);
    float cover = c.a;
    if (glass) {        // what is mirrored lies over what is seen through it
        float spark = clamp(max(shine.r, max(shine.g, shine.b)), 0.0, 1.0);
        cover = 1.0 - (1.0 - min(c.a, 1.0)) * (1.0 - much) * (1.0 - spark);
        col = (col * min(c.a, 1.0) * (1.0 - much) + around * much + shine) / max(cover, 0.01);
    } else col = mix(col, around, much) + shine;
    col = mix(col, 1.0 - 0.35 * exp(-(col - 0.65) / 0.35), step(0.65, col));    // bright paint keeps its shape
    c.rgb *= 0.52 + 0.48 * mix(craft_shade(p), 1.0, sea.l_shady.w);     // the game's light, far away
    return mix(c, vec4(col, cover), v_craft.w);
}

#include "wreck.glsl"
#include "ground.glsl"
#include "wall.glsl"

// The depth a thing would have had if the game did not draw it nearer than it is, see drawn_nearer in ps2_video.c.
float depth_before(float z, uint nearer) {
    z *= 16777215.0;
    if (nearer == 1u) z = min(z, max(0.8 * z, sqrt(1e8 + 24000.0 * z) - 1e4));
    if (nearer == 2u) z /= 1.5;
    return z / 16777215.0;
}

/* A letter with a dark edge may be drawn a little larger than it is: 0 beside its own texels. */
float in_letter(vec2 at, vec2 lo, vec2 hi) {
    vec2 off = max(lo - at, at - hi);
    return clamp(3.0 - 4.0 * max(off.x, off.y), 0.0, 1.0);
}

/* The frame around an enemy, see PS2_VK_RUV_MARK.  at: rows from its middle.  Its line has a dark edge to stand out against by day. */
vec4 mark(vec2 at, vec2 pixel, vec2 reach, bool hexagon, vec4 c) {
    const float LINE = 0.47, EDGE = 3.0;        // rows: half as wide as the line, and how far the edge reaches
    vec2 to = abs(at), way = to.x - reach.x > to.y - reach.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0);
    float from = max(to.x - reach.x, to.y - reach.y);
    if (hexagon) {      // its sides are upright, there is a corner at the top and one at the bottom
        vec2 roof = normalize(vec2(reach.y * 0.533, reach.x));
        float above = dot(to - vec2(0.0, reach.y), roof);
        way = to.x - reach.x > above ? vec2(1.0, 0.0) : roof;
        from = max(to.x - reach.x, above);
    }
    from = abs(from);
    float line = clamp((LINE - from) / length(way * pixel) + 0.5, 0.0, 1.0) * c.a;
    float dark = 0.5 * c.a * (1.0 - smoothstep(0.0, EDGE, from)) * (1.0 - line), all = line + dark;
    return vec4(c.rgb * (line + 0.25 * dark) / max(all, 1e-4), all);
}

void main() {
    out_blend = vec4(1.0);
    /* GS texels per pixel, taken here before anything can discard: a
       discarded neighbour leaves later derivatives undefined, which plain
       bilinear filtering never reads but anisotropic filtering does */
    vec2 gdx, gdy;
    {
        vec2 tcd = ((pc.flags.x >> 2) & 1u) != 0u
                 ? v_stq.xy : (v_stq.xy / max(v_stq.z, 1e-9)) * pc.tex_size;
        gdx = dFdx(tcd);
        gdy = dFdy(tcd);
    }
    vec2 tdx = vec2(0.0), tdy = vec2(0.0);
    /* upscaled sprites, and the mip level of a replacement texture
       (flags.y bits 2-9) */
    if ((pc.scale > 1.0 || ((pc.flags.y >> 2) & 255u) != 0u) && pc.flags.y != 0u) {
        tdx = gdx;
        tdy = gdy;
    }
#ifdef TOWN
    gl_FragDepth = gl_FragCoord.z;
#endif
    if ((pc.flags.w & 3u) == 1u) { out_color = vec4(1.0, 0.0, 1.0, 1.0); return; }
    if ((pc.flags.w & 3u) == 2u) { out_color = vec4(v_color.rgb, 1.0); return; }
    if ((KIND == 0u || KIND == 11u) && (v_round_uv & RUV_MARK) != 0u) {
        if (KIND == 11u) {          // what is nearer hides it, except for the player's own aircraft
            float z = texelFetch(dsttex, ivec2(gl_FragCoord.xy), 0).r;
            if (z > gl_FragCoord.z && z < pc.fogcol.x) discard;
        }
        out_color = mark(v_stq.xy, abs(vec2(gdx.x, gdy.y)), vec2(v_clamp & 0xFFFFu) / 256.0, (v_clamp.x & (1u << 31)) != 0u,
                         vec4(v_color.rgb * (128.0 / 255.0), v_color.a));
        out_blend = vec4(out_color.a);
        return;
    }
    vec4 c = v_color;
    uint f = pc.flags.x;
    if ((f & (1u << 24)) != 0u) {
        vec2 rg = texelFetch(tex, ivec2(gl_FragCoord.xy), 0).rg;
        uint green = uint(round(rg.y * 255.0));
        uint ta = (f >> ((green & 128u) != 0u ? 27u : 26u)) & 1u;
        if ((f & (1u << 28)) != 0u && uint(round(rg.x * 255.0)) == 0u && (green & 127u) == 0u)
            ta = 0u;
        green = (green & 127u) | (ta << 7);
        out_color = vec4(rg.x, float(green) / 255.0, rg.x, float(green) / 128.0);
        out_blend = vec4(1.0);
        return;
    }
    uint tfx  = f & 3u;
    bool fst  = ((f >> 2) & 1u) != 0u;
    bool ate  = ((f >> 3) & 1u) != 0u;
    uint atst = (f >> 4) & 7u;
    float aref = float((f >> 8) & 0xFFu) / 128.0;
    bool fge  = ((f >> 16) & 1u) != 0u;
    bool tcc  = ((f >> 17) & 1u) != 0u;
    bool afkeep = ((f >> 18) & 1u) != 0u;
    bool point = ((f >> 19) & 1u) != 0u;
    int hd = int((pc.flags.y >> 2) & 15u);
    if (hd > 0) point = false;
    bool point_rows = point && ((f >> 29) & 1u) != 0u;
    bool afonly = ((f >> 20) & 1u) != 0u;
    bool fba   = ((f >> 21) & 1u) != 0u;
    bool date  = ((f >> 22) & 1u) != 0u;
    bool datm  = ((f >> 23) & 1u) != 0u;
    if (date) {
        float ad = texelFetch(dsttex, ivec2(gl_FragCoord.xy), 0).a;
        if ((ad >= 1.0) != datm) discard;
    }
    /* TEX1.LCM=0: the GS picks the level per pixel, LOD = (log2(1/|Q|) << L) + K.
       The triangle is drawn once per level its LOD range touches; this draw
       keeps the pixels of its own level (nearest), or of [level, level + 1)
       and blends towards the next one (MMIN 3/5).  The two ends are open. */
    float mip_w = 0.0;
    if ((pc.mip & (1u << 20)) != 0u) {
        float lod = -log2(max(abs(v_stq.z), 1e-30)) * float(1u << ((pc.mip >> 12) & 3u))
                  + float(int(pc.mip << 20) >> 20) / 16.0;
        float n = float((pc.mip >> 14) & 7u);
        bool nearest = (pc.mip & (1u << 22)) != 0u;
        float lo = nearest ? n - 0.5 : n;
        float last = float((pc.mip >> 17) & 7u) - (nearest ? 0.0 : 1.0);
        if ((n > 0.0 && lod < lo) || (n < last && lod >= lo + 1.0)) discard;
        if ((pc.mip & (1u << 21)) != 0u) mip_w = clamp(lod - n, 0.0, 1.0);
    }

    vec2 tile = vec2(0.0);      // where in its picture a ground tile is looked up
    float edge = 0.0;           // of a caption: how much of its letters is right beside this place
    if (pc.flags.y != 0u) {
        vec2 tc;
        if (fst) tc = v_stq.xy;
        else     tc = (v_stq.xy / max(v_stq.z, 1e-9)) * pc.tex_size;
        uint ruv = v_round_uv & (RUV_SPRITE - 1u);
        bool sprite = (v_round_uv & RUV_SPRITE) != 0u;
        bool rt_up = pc.tex_scale > 1.0;
        ivec2 pix = ivec2(gl_FragCoord.xy);
        vec2 sub = vec2(0.0);
        if (pc.scale > 1.0) {
            vec2 nat = floor(gl_FragCoord.xy / pc.scale);
            sub = gl_FragCoord.xy - 0.5 - nat * pc.scale;
            pix = ivec2(nat);
            if (point && (sprite || rt_up))
                tc += (point_rows ? vec2(0.0) : tdx * ((nat.x + 0.5) * pc.scale - gl_FragCoord.x))
                    + tdy * ((nat.y + 0.5) * pc.scale - gl_FragCoord.y);
        }
        if (point && ruv != 0u) {
            if (!point_rows)
                tc.x = sprite_round(tc.x, ruv & 3u,
                    int((ruv >> 4) & 4095u) - 2048, pix.x);
            tc.y = sprite_round(tc.y, (ruv >> 2) & 3u,
                int((ruv >> 16) & 4095u) - 2048, pix.y);
        }
        vec2 lo = vec2(-1e6), hi = vec2(1e6);
        if ((v_round_uv & RUV_CLAMP) != 0u) {
            lo = vec2(float(int(v_clamp.x << 16) >> 16),
                      float(int(v_clamp.y << 16) >> 16)) / 16.0;
            hi = vec2(float(int(v_clamp.x) >> 16),
                      float(int(v_clamp.y) >> 16)) / 16.0;
            /* keep upscaled sub-pixels inside the texels the sprite samples
               at native resolution, so its edges do not bleed */
            if (!point && pc.scale > 1.0) tc = clamp(tc, lo, hi);
        }
        if (!point && (f & (1u << 25)) != 0u) tc -= 0.5;
        vec2 unwrapped_tc = tc;
        bool own = any(notEqual(pc.img_size, pc.tex_size));
        tc.x = gs_wrap(tc.x, pc.flags.z & 3u,
                       float(pc.clamp_uv.x), float(pc.clamp_uv.y),
                       pc.tex_size.x, own);
        tc.y = gs_wrap(tc.y, (pc.flags.z >> 2) & 3u,
                       float(pc.clamp_uv.z), float(pc.clamp_uv.w),
                       pc.tex_size.y, own);
        tile = tc;
        vec4 t;
        float foot = max(length(tdx), length(tdy));
        if (hd > 0) {
            t = sample_hd(tex, unwrapped_tc, pc.tex_size, pc.clamp_uv, hd, foot);
        } else if ((f & (1u << 30)) != 0u) {
            bool four = (f & (1u << 31)) != 0u;
            if (point) t = clut_rt_texel(ivec2(floor(tc + 1.0 / 32.0)), four);
            else       t = clut_rt_bilinear(unwrapped_tc, four);
        } else if (point) {
            ivec2 size = textureSize(tex, 0);
            ivec2 p = ivec2(floor(tc + (ruv == 0u ? 1.0 / 32.0 : 0.0)));
            if (rt_up) {
                int s = int(pc.tex_scale + 0.5);
                ivec2 k = clamp(ivec2(sub + 0.5), ivec2(0), ivec2(s - 1));
                if (tdx.x < 0.0) k.x = s - 1 - k.x;
                if (tdy.y < 0.0) k.y = s - 1 - k.y;
                p = p * s + k;
            }
            p = ((p % size) + size) % size;
            t = texelFetch(tex, p, 0);
        } else if ((pc.flags.z & 3u) == 3u || ((pc.flags.z >> 2) & 3u) == 3u
                   || (own && ((pc.flags.z & 3u) == 0u
                               || ((pc.flags.z >> 2) & 3u) == 0u))) {
            if (rt_up) t = sample_region_repeat_up(unwrapped_tc);
            else       t = sample_region_repeat(unwrapped_tc);
        } else {
            vec2 r = vec2(aniso_reach(tc.x, pc.flags.z & 3u, float(pc.clamp_uv.x),
                                      float(pc.clamp_uv.y), pc.tex_size.x),
                          aniso_reach(tc.y, (pc.flags.z >> 2) & 3u, float(pc.clamp_uv.z),
                                      float(pc.clamp_uv.w), pc.tex_size.y));
            t = textureGrad(tex, (tc + 0.5) / pc.img_size,
                            clamp(gdx, -r, r) / pc.img_size, clamp(gdy, -r, r) / pc.img_size);
        }
        if (mip_w > 0.0) {
            vec2 st = fst ? v_stq.xy / pc.tex_size : v_stq.xy / max(v_stq.z, 1e-9);
            t = mix(t, sample_next_level(st, point, (f & (1u << 25)) != 0u, foot), mip_w);
        }
        if (WALLS && !point) t = wall(t, unwrapped_tc, gdx, gdy, max(hd, 1));
        if (KIND == 9u) {
            vec2 size = hd > 0 ? pc.tex_size : pc.img_size;
            bool soft = pc.fogcol.y > 0.0;      // for small letters: a shadow around them that fades within two pixels of the game's
            for (int i = 0; i < (soft ? 63 : 8); i++) {
                float way = 0.785398 * float(i);
                vec2 to = soft ? vec2(0.5 * float(i % 9 - 4), 0.65 * float(i / 9 - 3)) : vec2(cos(way), sin(way)), beside = pc.scale * (to.x * gdx + to.y * gdy);
                float there = textureLod(tex, clamp(unwrapped_tc + beside + 0.5, lo, hi) / size, 0.0).a * in_letter(v_stq.xy + beside, lo, hi);
                edge = soft ? edge + 0.15 * exp(-0.7 * dot(to, to)) * there : max(edge, there);
            }
            t *= in_letter(v_stq.xy, lo, hi);
            edge = clamp((edge - t.a) * c.a, 0.0, 1.0);
        }
        if ((pc.flags.y & 2u) != 0u) {
            /* PSMT8H read from a render target: the index is the pixel's alpha
               byte (targets keep alpha as a/128), looked up in the palette
               texture bound where a GPU-drawn CLUT would be */
            uint idx = min(uint(t.a * 128.0 + 0.5), 255u);
            t = texelFetch(clutrt, ivec2(int(idx), 0), 0);
        }
        float af = c.a;
        vec3 rgb;
        float a;
        if (tfx == 1u) {
            rgb = t.rgb;
            a   = tcc ? t.a : af;
        } else if (tfx == 0u) {
            rgb = t.rgb * c.rgb;
            a   = tcc ? t.a * af : af;
        } else if (tfx == 2u) {
            rgb = t.rgb * c.rgb + af * (128.0 / 255.0);
            a   = tcc ? t.a + af : af;
        } else {
            rgb = t.rgb * c.rgb + af * (128.0 / 255.0);
            a   = tcc ? t.a : af;
        }
        c = vec4(rgb, a);
        if (KIND == 5u || KIND == 6u) c = craft(c, t.rgb);
        else if (KIND == 8u) c = wreck(c, t.rgb);
        else if (KIND > 1u && KIND < 5u) c = effect(c, unwrapped_tc, gdx, gdy, hd);
    } else {
        c.rgb *= 128.0 / 255.0;
    }

    float water = KIND == 1u ? open_water(c.a) : 0.0;
    float solid = 1.0;      // less where the game's ground, and what stands on it, thins out before its end
    if (KIND == 10u) solid = clamp(v_stq.x + ((f & (1u << 25)) != 0u ? 0.5 : 1.0), 0.0, 1.0);       // a strip of a film sets in over the one before
    if (HAZY) {
        float ahead = 1.0 / nearness(gl_FragCoord.z);
        vec3 to = look(gl_FragCoord.xy / pc.scale);
        if (KIND == 1u) {
            // the depth is too coarse for the way the ground slopes; what the game looks its picture up with tells the same, but finely
            float same = nearness(v_corner.x) * v_stq.z / v_corner.y;
            if (abs(same * ahead - 1.0) < 1e-3) ahead = 1.0 / same;
            vec3 p = out_there(to * ahead / 4.92), px = dFdx(p), py = dFdy(p), n = normalize(cross(px, py));
            dots_at = tile;
            place_at = sea.eye.xy + p.xy;
            dots_open = tcc;
            dots_within = vec4(pc.clamp_uv.xz, pc.clamp_uv.yw);
            float finer = float(max((pc.flags.y >> 2) & 15u, 1u));
            dots_all = pc.img_size / finer;
            dots_level = log2(finer);
            // from the middle of the tile, or close by it is not exact enough: a tree would have a shadow at one pixel, and none at the next
            vec2 dots = v_craft.xy / v_stq.z * pc.tex_size;
            dots_per_metre = mat2(dFdx(dots), dFdy(dots)) * inverse(mat2(px.xy, py.xy));
            float a = length(px), b = length(py), foot = pow(max(a, b), 0.7) * pow(min(a, b), 0.3);     // less than it is where one looks along the ground
            if (n.z < 0.0) n = -n;
            if (water < 1.0) c.rgb = to_next_tile(c.rgb);
            float hidden = water > 0.0 ? behind_house(p, n, px, py) : 0.0;
            bool wet = hidden > 0.0 && water > 0.5;
            water *= 1.0 - hidden;
            if (hidden > 0.5) c.a = 1.0;
            if (water < 1.0) {
                vec3 land = close_ground(c.rgb, p, n, foot, dots_about(tile, c.rgb), 0.3 + 0.7 * past_clouds(p, 1.0), px, py, wet);
                c.rgb = wet ? land : mix(land, c.rgb, water);
            }
#ifdef TOWN
            if (house_near > 0.0) {
                ahead *= 1.0 - house_near;
                gl_FragDepth = of_house(max(sea.depth.x / ahead - sea.depth.y, gl_FragCoord.z));
            }
#endif
        }
        if (KIND < 2u) c.rgb *= in_the_light(out_there(to * ahead / 4.92), ahead / 4.92 * sea.l_lens.x / pc.scale, KIND == 1u);
        if (KIND == 1u) c.rgb = not_bleached(c.rgb);
        if (KIND < 2u) c.rgb = min(c.rgb, 1.0);
        c.rgb = mix(haze_along(normalize(to)), c.rgb, clear_after(ahead / 4.92 * length(to)));
        solid = 1.0 - smoothstep(sea.reach.y, sea.reach.z, ahead);
        if (solid <= 0.0) discard;
    } else if (fge) c.rgb = mix(pc.fogcol.rgb, c.rgb, clamp(v_fog, 0.0, 1.0));
    if (KIND == 7u) {   // they fade in steps of one level, which are seen as rings
        vec3 to = normalize(look(gl_FragCoord.xy / pc.scale));
        if (pc.flags.y == 0u) c.rgb = beside_sun(min(c.rgb, 1.0), dot(to, sea.l_to.xyz), sea.shine.z, sea.high.rgb, sea.l_glow);
        else {              // before a bright sky there is less of the halo to be seen
            vec3 sky = sea_sky(dot(to, sea.rise.xyz));
            c.rgb *= 1.0 - 0.6 * sea.l_glow.w * smoothstep(0.5, 1.0, min(sky.r, min(sky.g, sky.b)));
        }
        c.rgb += grain(gl_FragCoord.xy) * min(c.rgb * 255.0, 1.0);
    }
    if (water > 0.0) c.rgb = mix(c.rgb, sea_tile(gl_FragCoord.xy / pc.scale, gl_FragCoord.z), water);

    if (KIND == 9u) {       // light, and a dark edge around it
        float much = clamp(c.a, 0.0, 1.0);
        out_color = vec4(c.rgb * much, c.a);
        out_blend = vec4(1.0 - pc.fogcol.x * edge);
        return;
    }
    if (ate) {
        bool pass;
        if      (atst == 0u) pass = false;
        else if (atst == 1u) pass = true;
        else if (atst == 2u) pass = c.a <  aref;
        else if (atst == 3u) pass = c.a <= aref;
        else if (atst == 4u) pass = abs(c.a - aref) < (0.5 / 128.0);
        else if (atst == 5u) pass = c.a >= aref;
        else if (atst == 6u) pass = c.a >  aref;
        else                 pass = abs(c.a - aref) >= (0.5 / 128.0);
        if (afonly ? pass : (!pass && afkeep)) discard;
    }

    if (PAST) {
        vec2 xy = gl_FragCoord.xy / pc.scale;
        // with 256 only the dust in this draw is drawn nearer than it is
        bool other = (pc.flags.w & 256u) != 0u && (any(lessThan(v_stq.xy, vec2(63.0))) || any(greaterThan(v_stq.xy, vec2(97.0))));
        float z = depth_before(gl_FragCoord.z, other ? 0u : pc.flags.w >> 6 & 3u);
        vec4 before = clouds_before(clutrt, clouds, xy / vec2(textureSize(clutrt, 0)), z <= SKY ? 1e6 : 1.0 / (4.92 * nearness(z)), haze_there(xy));
        if ((pc.flags.w & 32u) != 0u) solid *= before.a;    // light
        else if (before.a < 1.0) {                          // smoke
            solid *= covers(before.a);
            c.rgb = min(c.rgb, 1.0) * before.a + before.rgb;
        }
    }
    out_blend = vec4(0.0, 0.0, 0.0, solid * ((pc.flags.w & 8u) != 0u ? 1.0 : clamp(max(c.a, water), 0.0, 1.0)));
    if (fba) c.a = max(c.a, 1.0);
    out_color = clamp(c, vec4(0.0), vec4(2.0));
}
