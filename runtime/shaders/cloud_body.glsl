// How dense the clouds are, shared by cloud.frag and cloud_way.frag.  Needs sampler3D noise: r: billows, gba: finer and finer
// cells, and sampler2D map: r: how thick the layer is there, g: how high it swells up.
#include "cloud.glsl"

const float THICK = 0.012;      // light lost per metre where they are densest; ps2_cloud.c has it too
const float FLAT = 1.5;         // the billows are so much wider than high; there, too
const float TALL = 3.2;         // the highest towers reach so much higher than the rest of the layer; there, too
float wisps = 0.5;              // the finest billows at the last place looked at closely
float soft = 0.0;               // 1 for what is close by: whoever flies through sees veils, no edges

// From where to where a line of sight is in the layer.  way: its direction, most: how far it goes.
vec2 layer_on(vec3 way, float most) {
    float top = cloud.layer.x + TALL * cloud.layer.y, bottom = cloud.layer.x - cloud.layer.z;
    float z = abs(way.z) < 1e-5 ? 1e-5 : way.z;
    vec2 t = vec2(bottom, top) / z;
    return vec2(max(min(t.x, t.y), 0.6 * cloud.down.w), min(max(t.x, t.y), min(most, cloud.map.w)));
}

// How long the step from here is: short ones close to the camera, and longer the farther away.
const int LEAP = 5;             // so many of them at once where there is no cloud
float stride(float far) { return max(min(5.0 + 0.1 * far, 1200.0 / cloud.ahead.w), 0.2 * far / cloud.ahead.w); }

// How thick the layer is over a place, and how high it swells up.  p: from the camera, wide: how much of it one look takes in.
vec2 cover(vec3 p, float wide) {
    return textureLod(map, cloud.map.xy + vec2(p.x, -p.y) * cloud.map.z, log2(max(wide / 300.0, 1.0))).rg;
}

// How far within the bounds of the clouds a place is: 0 at the edge, 1 in the middle of the thickest.  z: above the layer's middle.
float within(float z, vec2 much) {
    float tower = clamp(2.3 * much.g - 1.05, 0.0, 1.0) * clamp(1.6 * much.r - 0.4, 0.0, 1.0);
    z /= z > 0.0 ? cloud.layer.y * (0.40 + 0.60 * much.g + (TALL - 1.0) * tower) : cloud.layer.z * (0.70 + 0.30 * much.g);
    return much.r - z * z;
}

// 0 in the layer, 1 high up in a tower.
float in_tower(float z) { return clamp(z / cloud.layer.y - 0.6, 0.0, 1.0); }

// How much of the finest billows is to be seen so far away.
float detail(float far) {
    soft = 1.0 - smoothstep(30.0, 450.0, far);
    return 1.0 - 0.7 * smoothstep(8000.0, 30000.0, far);
}

// How dense the cloud is there, 0 to 1.
float density(vec3 p, float fine, float wide) {
    vec2 much = cover(p, wide);
    float z = p.z - cloud.layer.x, inside = within(z, much);
    if (inside <= 0.0) return 0.0;
    vec3 at = p * vec3(1.0, 1.0, FLAT) * cloud.layer.w + cloud.from.xyz, c = vec3(0.0);
    if (fine > 0.0) {
        c = textureLod(noise, at * 3.1 + 0.31, 0.0).gba;
        at += 0.07 * (c - 0.5);             // bent by finer ones: the noise has too few values to be round close by
        z += 0.035 / cloud.layer.w * (1.0 + in_tower(z)) * max(0.75 - dot(c, vec3(0.5, 0.3, 0.2)), 0.0) * smoothstep(0.0, 0.4, z / cloud.layer.y);
        inside = within(z, much);           // and so is the top, which would be a plain dome else
        if (inside <= 0.0) return 0.0;
    }
    // a tower is filled less: its outline is that of its billows, and not a smooth cone
    float rise = in_tower(z), rough = 1.0 - fine;
    float d = textureLod(noise, at, 0.0).r - mix(0.70, 0.12, sqrt(inside * (1.0 - (0.45 + 0.5 * rough) * rise))) + 0.10 * rough * (1.0 - 0.5 * rise) + 0.05 * soft;
    if (d <= 0.0) return 0.0;
    if (fine > 0.0) {
        vec3 e = textureLod(noise, at * 9.7 + 0.77, 0.0).gba;
        wisps = 0.65 * dot(c, vec3(0.5, 0.3, 0.2)) + 0.35 * mix(dot(e, vec3(0.4, 0.35, 0.25)), 0.5, soft);
        d -= fine * (1.0 - wisps) * 0.50 * (1.0 - smoothstep(0.1, 0.6, d));
    }
    d = clamp(d * mix(2.4, 6.0, fine * (1.0 - 0.4 * soft)), 0.0, 1.0) * smoothstep(0.0, 0.12, inside);
    return cloud.down.w > 0.0 ? d * smoothstep(0.6, 1.0, length(p) / cloud.down.w) : d;
}
