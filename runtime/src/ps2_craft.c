/* Light on aircraft and other solid objects: see ps2_craft.h. */
#include "ps2_craft.h"
#include <math.h>
#include <string.h>

typedef ps2_craft_vec vec;

static vec sub(vec a, vec b) { return (vec){ a.x - b.x, a.y - b.y, a.z - b.z }; }
static float dot(vec a, vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static vec cross(vec a, vec b) {
    return (vec){ a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
static vec scale(vec a, float k) { return (vec){ a.x * k, a.y * k, a.z * k }; }

#define CORNERS (3u * PS2_CRAFT_TRIS)
#define SLOTS   (1u << 16)
#define NONE    0xFFFFFFFFu

static u32 mix_bits(u32 h) {
    h ^= h >> 16; h *= 0x7FEB352Du;
    h ^= h >> 15; h *= 0x846CA68Bu;
    return h ^ (h >> 16);
}

void ps2_craft_normals(const ps2_cloud_camera *cam, const ps2_craft_vec *corner, u32 tris,
                       ps2_craft_vec *view, ps2_craft_vec *normal) {
    static u32 slot[SLOTS], point[CORNERS], next[CORNERS], head[CORNERS];
    static struct { u32 a, b, tri[2]; s8 way[2]; u8 n; } edge[CORNERS];
    static u32 side[CORNERS], stack[PS2_CRAFT_TRIS];
    static vec face[PS2_CRAFT_TRIS];        /* across it, as long as its area */
    static float inv[PS2_CRAFT_TRIS];
    static s8 turned[PS2_CRAFT_TRIS];
    u32 n, i, t, k, points = 0, edges = 0;
    if (tris > PS2_CRAFT_TRIS) tris = PS2_CRAFT_TRIS;
    n = 3u * tris;

    /* corners at the same place are one point */
    memset(slot, 0xFF, sizeof slot);
    for (i = 0; i < n; i++) {
        u32 bits[3], h;
        double far = cam->depth[0] / ((double)corner[i].z + cam->depth[1]);
        view[i].x = (float)((corner[i].x - cam->cx) / cam->fx * far);
        view[i].y = (float)((corner[i].y - cam->cy) / cam->fy * far);
        view[i].z = (float)far;
        memcpy(bits, &corner[i], sizeof bits);
        h = mix_bits(bits[0] ^ mix_bits(bits[1] ^ mix_bits(bits[2]))) & (SLOTS - 1u);
        while (slot[h] != NONE && memcmp(&corner[head[slot[h]]], &corner[i], sizeof *corner)) h = (h + 1u) & (SLOTS - 1u);
        if (slot[h] == NONE) {
            slot[h] = points;
            head[points++] = i;
            next[i] = NONE;
        } else {
            next[i] = next[head[slot[h]]];
            next[head[slot[h]]] = i;
        }
        point[i] = slot[h];
    }

    /* the strips lost which side of a triangle is outside; two that share an edge
       and run along it in opposite directions have the same side out */
    memset(slot, 0xFF, sizeof slot);
    for (t = 0; t < tris; t++) {
        float size;
        face[t] = cross(sub(view[3 * t + 1], view[3 * t]), sub(view[3 * t + 2], view[3 * t]));
        size = sqrtf(dot(face[t], face[t]));
        inv[t] = size > 1e-6f ? 1.0f / size : 0.0f;
        turned[t] = 0;
        for (k = 0; k < 3; k++) {
            u32 a = point[3 * t + k], b = point[3 * t + (k + 1) % 3], h;
            int way = a < b ? 1 : -1;
            side[3 * t + k] = NONE;
            if (a == b || inv[t] == 0.0f) continue;
            if (way < 0) { u32 c = a; a = b; b = c; }
            h = mix_bits(a * 0x9E3779B1u ^ b) & (SLOTS - 1u);
            while (slot[h] != NONE && (edge[slot[h]].a != a || edge[slot[h]].b != b)) h = (h + 1u) & (SLOTS - 1u);
            if (slot[h] == NONE) {
                slot[h] = edges;
                edge[edges].a = a;
                edge[edges].b = b;
                edge[edges++].n = 0;
            }
            i = slot[h];
            side[3 * t + k] = i;
            if (edge[i].n < 2) {
                edge[i].tri[edge[i].n] = t;
                edge[i].way[edge[i].n] = (s8)way;
            }
            if (edge[i].n < 3) edge[i].n++;
        }
    }
    for (i = 0; i < tris; i++) {
        u32 deep = 0;
        if (turned[i]) continue;
        turned[i] = 1;
        stack[deep++] = i;
        while (deep) {
            t = stack[--deep];
            for (k = 0; k < 3; k++) {
                u32 e = side[3 * t + k], o;
                if (e == NONE || edge[e].n != 2) continue;     /* open, or more than two meet */
                o = edge[e].tri[0] == t;
                if (turned[edge[e].tri[o]]) continue;
                turned[edge[e].tri[o]] = (s8)(edge[e].way[0] == edge[e].way[1] ? -turned[t] : turned[t]);
                stack[deep++] = edge[e].tri[o];
            }
        }
        /* a stack entry is made once for each triangle, so it never overflows */
    }

    /* a corner faces the way its neighbours do, except across a sharp edge */
    for (i = 0; i < n; i++) {
        vec own, sum;
        float size, away;
        t = i / 3u;
        if (inv[t] == 0.0f) { normal[i] = (vec){ 0, 0, -1 }; continue; }
        own = scale(face[t], inv[t] * turned[t]);
        sum = scale(own, 1.0f / inv[t]);
        for (k = head[point[i]]; k != NONE; k = next[k]) {
            u32 o = k / 3u;
            float near;
            if (o == t || inv[o] == 0.0f) continue;
            near = dot(own, face[o]) * inv[o] * turned[o];
            near = (near - 0.2f) / 0.4f;        /* round parts have as few as eight sides */
            if (near <= 0.0f) continue;
            if (near > 1.0f) near = 1.0f;
            near *= turned[o];
            sum.x += near * face[o].x; sum.y += near * face[o].y; sum.z += near * face[o].z;
        }
        size = sqrtf(dot(sum, sum));
        away = dot(own, view[3 * t]) > 0.0f ? -1.0f : 1.0f;     /* seen from the other side */
        normal[i] = scale(sum, size > 1e-9f ? away / size : 0.0f);
    }
}

void ps2_craft_shine(const ps2_cloud_camera *cam, float s, float t, ps2_craft_vec *normal) {
    vec east = { (float)cam->right[0], (float)cam->down[0], (float)cam->ahead[0] };
    vec north = { (float)cam->right[1], (float)cam->down[1], (float)cam->ahead[1] };
    vec up = { (float)cam->right[2], (float)cam->down[2], (float)cam->ahead[2] };
    vec best = *normal;
    float e = 2.0f * s - 1.0f, n = 1.0f - 2.0f * t, h, fit = 0.5f;
    int back;
    if (!(e >= -1.1f && e <= 1.1f && n >= -1.1f && n <= 1.1f)) return;
    h = 1.0f - e * e - n * n;
    h = h > 0.0f ? sqrtf(h) : 0.0f;
    if (dot(up, *normal) < 0.0f) h = -h;
    /* a thin part may be seen from behind: then both parts point the other way */
    for (back = 0; back < 2; back++) {
        float o = back ? -1.0f : 1.0f, near, size;
        vec v = { o * (e * east.x + n * north.x) + h * up.x,
                  o * (e * east.y + n * north.y) + h * up.y,
                  o * (e * east.z + n * north.z) + h * up.z };
        size = sqrtf(dot(v, v));
        if (size < 0.5f) continue;
        near = dot(v, *normal) / size;
        if (near <= fit) continue;
        fit = near;
        best = scale(v, 1.0f / size);
    }
    *normal = best;
}

u32 ps2_craft_shadow(const ps2_craft_vec *view, u32 tris, u8 *casts, ps2_craft_vec *place,
                     ps2_craft_uniform *u) {
    const float REACH = 250.0f;         /* about 50 m */
    vec sun = { u->sun[0], u->sun[1], u->sun[2] }, up = { u->up[0], u->up[1], u->up[2] };
    vec axis[3], at = {0, 0, 0};
    float best = 1e30f, lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, wide, size;
    u32 t, k, c, n = 0;
    u->up[3] = 0.0f;
    u->sun[3] = 0.0f;
    for (t = 0; t < tris; t++) {
        const vec *v = &view[3 * t];
        if (casts[t] && dot(v[0], v[0]) < best) { best = dot(v[0], v[0]); at = v[0]; }
    }
    if (best > 1500.0f * 1500.0f) return 0;
    axis[0] = cross(sun, up);
    size = sqrtf(dot(axis[0], axis[0]));
    if (size < 0.02f) {
        axis[0] = cross(sun, (vec){ 1, 0, 0 });
        size = sqrtf(dot(axis[0], axis[0]));
        if (size < 0.02f) return 0;
    }
    axis[0] = scale(axis[0], 1.0f / size);
    axis[1] = cross(axis[0], sun);
    axis[2] = sun;                      /* the greater, the nearer to the sun */
    for (t = 0; t < tris; t++) {
        const vec *v = &view[3 * t];
        vec far = sub(v[0], at);
        if (!casts[t] || dot(far, far) > REACH * REACH) { casts[t] = 0; continue; }
        n++;
        for (k = 0; k < 3; k++) for (c = 0; c < 3; c++) {
            float p = dot(axis[c], v[k]);
            if (p < lo[c]) lo[c] = p;
            if (p > hi[c]) hi[c] = p;
        }
    }
    if (!n) return 0;
    wide = hi[0] - lo[0] > hi[1] - lo[1] ? hi[0] - lo[0] : hi[1] - lo[1];
    wide = wide * 1.04f + 1.0f;
    for (c = 0; c < 3; c++) {
        float s = 1.0f / (c < 2 ? wide : (hi[2] - lo[2]) * 1.04f + 1.0f);
        u->map[c][0] = axis[c].x * s;
        u->map[c][1] = axis[c].y * s;
        u->map[c][2] = axis[c].z * s;
        u->map[c][3] = 0.5f - 0.5f * (lo[c] + hi[c]) * s;
    }
    for (t = 0; t < tris; t++) {
        if (!casts[t]) continue;
        for (k = 0; k < 3; k++) {
            const vec *v = &view[3 * t + k];
            place->x = u->map[0][0] * v->x + u->map[0][1] * v->y + u->map[0][2] * v->z + u->map[0][3];
            place->y = u->map[1][0] * v->x + u->map[1][1] * v->y + u->map[1][2] * v->z + u->map[1][3];
            place->z = u->map[2][0] * v->x + u->map[2][1] * v->y + u->map[2][2] * v->z + u->map[2][3];
            place++;
        }
    }
    u->sun[3] = 1.0f / wide;
    u->up[3] = 1.0f;
    return n;
}

void ps2_craft_sky(const ps2_cloud_camera *cam, const ps2_sky_point *p, u32 n,
                   const float *haze, ps2_craft_uniform *u) {
    static float kept[2][3];
    static int known[2];
    float sum[2][3] = {{0}}, count[2] = {0};
    u32 i;
    int k, c;
    for (i = 0; i < n; i++) {
        double x = (p[i].x - cam->cx) / cam->fx, y = (p[i].y - cam->cy) / cam->fy;
        double up = (x * cam->right[2] + y * cam->down[2] + cam->ahead[2]) / sqrt(x * x + y * y + 1.0);
        k = up > 0.35 ? 1 : up > -0.02 && up < 0.12 ? 0 : -1;
        if (k < 0) continue;
        sum[k][0] += p[i].r; sum[k][1] += p[i].g; sum[k][2] += p[i].b;
        count[k] += 1.0f;
    }
    for (k = 0; k < 2; k++) {
        float *out = k ? u->sky : u->skyline;
        if (count[k] > 0.0f)
            for (c = 0; c < 3; c++) {
                float now = sum[k][c] / count[k];
                kept[k][c] = known[k] ? kept[k][c] + 0.05f * (now - kept[k][c]) : now;
            }
        if (count[k] > 0.0f) known[k] = 1;
        for (c = 0; c < 3; c++) out[c] = known[k] ? kept[k][c] : haze[c] * (k ? 0.75f : 1.0f);
    }
}
