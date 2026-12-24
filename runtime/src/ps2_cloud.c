#include "ps2_cloud.h"

#include <math.h>
#include <string.h>

#define UNITS 4.92              /* game units in a metre */

static double dot3(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

int ps2_cloud_game_camera(const float *m, float fx, float fy, float w, float h,
                          ps2_cloud_camera *cam) {
    int i, k;
    cam->ok = 0;
    for (i = 0; i < 16; i++) if (!isfinite(m[i])) return 0;
    if (!(fx > 50.0f && fx < 20000.0f && fy > 50.0f && fy < 20000.0f)) return 0;
    for (i = 0; i < 3; i++)
        for (k = i; k < 3; k++) {
            const float *a = m + 4 * i, *b = m + 4 * k;
            double d = (double)a[0] * b[0] + (double)a[1] * b[1] + (double)a[2] * b[2];
            if (fabs(d - (i == k)) > 0.01) return 0;
        }
    /* the rows are the world's axes in the picture: x east, y down, z north */
    for (i = 0; i < 3; i++) {
        double *axis = i == 0 ? cam->right : i == 1 ? cam->down : cam->ahead;
        axis[0] = m[i];
        axis[1] = m[8 + i];
        axis[2] = -m[4 + i];
    }
    for (i = 0; i < 3; i++)
        cam->at[i] = -(cam->right[i] * m[12] + cam->down[i] * m[13] + cam->ahead[i] * m[14]) / UNITS;
    cam->fx = fx;
    cam->fy = fy;
    cam->cx = 0.5 * w;
    cam->cy = 0.5 * h;
    cam->ok = 1;
    return 1;
}

void ps2_cloud_sea_camera(const ps2_sea_camera *sea, ps2_cloud_camera *cam) {
    int i;
    cam->ok = sea->ok;
    for (i = 0; i < 3; i++) {
        double *axis = i == 0 ? cam->right : i == 1 ? cam->down : cam->ahead;
        axis[0] = sea->east[i];
        axis[1] = sea->north[i];
        axis[2] = sea->up[i];
        cam->at[i] = sea->at[i];
    }
    cam->fx = sea->focal / sea->pixel_shape;
    cam->fy = sea->focal;
    cam->cx = sea->cx;
    cam->cy = sea->cy;
}

double ps2_cloud_camera_gap(const ps2_cloud_camera *a, const ps2_cloud_camera *b) {
    double gap = 0.0;
    int i;
    for (i = 0; i < 3; i++) {
        gap = fmax(gap, fabs(a->right[i] - b->right[i]));
        gap = fmax(gap, fabs(a->down[i] - b->down[i]));
        gap = fmax(gap, fabs(a->ahead[i] - b->ahead[i]));
    }
    return gap;
}

/* The game draws a cloud at twice the stored depth of its distance, so that it is never
   cut by hills behind it. */
static double card_distance(const ps2_cloud_camera *cam, float z) {
    return cam->depth[0] / (0.5 * (double)z + cam->depth[1]) / UNITS;
}

static float seed_of(const ps2_cloud *c) {      /* keeps its look when met again */
    double r = floor(c->radius[0] / 40.0) * 0.6180339887 + floor(c->radius[1] / 40.0) * 0.7548776662;
    return (float)(r - floor(r));
}

/* Where the cloud's card is on the screen.  Returns its distance. */
static double card_of(const ps2_cloud *c, const ps2_cloud_camera *cam, double *x, double *y) {
    double v[3], d;
    int i;
    for (i = 0; i < 3; i++) v[i] = c->at[i] - cam->at[i];
    d = dot3(v, cam->ahead);
    if (d > 1.0) {
        *x = cam->cx + cam->fx * dot3(v, cam->right) / d;
        *y = cam->cy + cam->fy * dot3(v, cam->down) / d;
    }
    return d;
}

void ps2_cloud_follow(ps2_cloud_sky *sky, const ps2_cloud_camera *cam,
                      const ps2_cloud_card *cards, u32 n, float w, float h) {
    double step[3];
    int seen[PS2_CLOUD_KNOWN] = {0};
    int i, cut;
    u32 k;
    if (!cam->ok) return;
    for (i = 0; i < 3; i++) step[i] = cam->at[i] - sky->at[i];
    cut = !sky->any || dot3(step, step) > 1500.0 * 1500.0;     /* another scene, or moved by a script */
    memcpy(sky->at, cam->at, sizeof sky->at);
    sky->any = 1;
    for (k = 0; k < n; k++) {
        const ps2_cloud_card *c = &cards[k];
        double d = card_distance(cam, c->z), at[3], radius[2], best = 1e30;
        float solid = c->alpha / 128.0f;
        int found = -1, spare = -1;
        if (d < 50.0 || !(c->rx > 0.5f) || !(c->ry > 0.5f)) continue;
        for (i = 0; i < 3; i++)
            at[i] = cam->at[i] + d * (cam->ahead[i] + cam->right[i] * (c->x - cam->cx) / cam->fx
                                      + cam->down[i] * (c->y - cam->cy) / cam->fy);
        radius[0] = d * c->rx / cam->fx;
        radius[1] = d * c->ry / cam->fy;
        for (i = 0; i < PS2_CLOUD_KNOWN; i++) {
            ps2_cloud *o = &sky->cloud[i];
            double v[3], gap;
            if (!o->used) { if (spare < 0) spare = i; continue; }
            if (seen[i] || fabs(o->radius[0] / radius[0] - 1.0) > 0.03) continue;
            v[0] = o->at[0] - at[0]; v[1] = o->at[1] - at[1]; v[2] = o->at[2] - at[2];
            gap = dot3(v, v);
            if (gap < best && gap < (150.0 + 0.04 * d) * (150.0 + 0.04 * d)) { best = gap; found = i; }
        }
        if (found >= 0) {
            ps2_cloud *o = &sky->cloud[found];
            double d1 = d / radius[0];
            for (i = 0; i < 3; i++) o->at[i] += 0.1 * (at[i] - o->at[i]);
            o->radius[0] += 0.1 * (radius[0] - o->radius[0]);
            o->radius[1] += 0.1 * (radius[1] - o->radius[1]);
            /* the game fades a card out before the player reaches it: this one stays */
            if (d1 > 2.5 || solid > o->solid) o->solid = solid;
            o->missed = 0;
            seen[found] = 1;
            continue;
        }
        if (spare < 0) {        /* forget the one not seen for longest */
            u32 longest = 0;
            for (i = 0; i < PS2_CLOUD_KNOWN; i++)
                if (!seen[i] && sky->cloud[i].missed > longest) { longest = sky->cloud[i].missed; spare = i; }
            if (spare < 0) continue;
        }
        {   ps2_cloud *o = &sky->cloud[spare];
            memset(o, 0, sizeof *o);
            memcpy(o->at, at, sizeof at);
            memcpy(o->radius, radius, sizeof radius);
            o->solid = o->shown = solid;
            o->seed = seed_of(o);
            o->used = 1;
            seen[spare] = 1;
        }
    }
    for (i = 0; i < PS2_CLOUD_KNOWN; i++) {
        ps2_cloud *o = &sky->cloud[i];
        double x = 0.0, y = 0.0, d;
        if (!o->used) continue;
        if (!seen[i]) {
            o->missed++;
            if (cut) { o->used = 0; continue; }
            d = card_of(o, cam, &x, &y);
            /* well inside the picture and not near, yet not drawn: the game dropped it */
            if (d > 2.5 * o->radius[0] && x > 0.1 * w && x < 0.9 * w && y > 0.1 * h && y < 0.9 * h) {
                o->solid = 0.0f;
                if (o->shown < 0.01f) { o->used = 0; continue; }
            }
        }
        o->shown += fminf(fmaxf(o->solid - o->shown, -0.02f), 0.02f);
    }
}

u32 ps2_cloud_view(const ps2_cloud_sky *sky, const ps2_cloud_camera *cam,
                   float w, float h, ps2_cloud_uniform *u) {
    struct { double d; int i; } list[PS2_CLOUD_KNOWN];
    u32 n = 0, k;
    int i;
    double side = hypot(0.5 * w / cam->fx, 1.0), high = hypot(0.5 * h / cam->fy, 1.0);
    if (!cam->ok) return 0;
    for (i = 0; i < PS2_CLOUD_KNOWN; i++) {
        const ps2_cloud *c = &sky->cloud[i];
        double v[3], r, z, d;
        u32 at;
        if (!c->used || c->shown <= 0.004f) continue;
        for (k = 0; k < 3; k++) v[k] = c->at[k] - cam->at[k];
        r = fmax(c->radius[0], c->radius[1]);
        z = dot3(v, cam->ahead);
        if (z < -r || fabs(dot3(v, cam->right)) > 0.5 * w / cam->fx * z + r * side
            || fabs(dot3(v, cam->down)) > 0.5 * h / cam->fy * z + r * high) continue;
        d = sqrt(dot3(v, v));
        for (at = n++; at > 0 && list[at - 1].d > d; at--) list[at] = list[at - 1];
        list[at].d = d;
        list[at].i = i;
    }
    if (n > PS2_CLOUD_MOST) n = PS2_CLOUD_MOST;
    for (k = 0; k < n; k++) {
        const ps2_cloud *c = &sky->cloud[list[k].i];
        for (i = 0; i < 3; i++) u->place[k][i] = (float)(c->at[i] - cam->at[i]);
        u->place[k][3] = c->seed;
        u->size[k][0] = (float)c->radius[0];
        u->size[k][1] = (float)c->radius[1];
        u->size[k][2] = c->shown;
        u->size[k][3] = 0.0f;
    }
    for (i = 0; i < 3; i++) {
        u->right[i] = (float)cam->right[i];
        u->down[i] = (float)cam->down[i];
        u->ahead[i] = (float)cam->ahead[i];
    }
    u->right[3] = (float)n;
    u->lens[0] = (float)cam->fx;
    u->lens[1] = (float)cam->fy;
    u->lens[2] = (float)cam->cx;
    u->lens[3] = (float)cam->cy;
    return n;
}

static u32 mix_bits(u32 x, u32 y, u32 z, u32 salt) {
    u32 v = x * 1597334673u ^ y * 3812015801u ^ z * 2798796415u ^ salt * 1979697957u;
    v ^= v >> 15; v *= 2246822519u;
    v ^= v >> 13; v *= 3266489917u;
    return v ^ (v >> 16);
}

/* one minus the distance to the nearest of a point in every cell; `cells` to a side, repeating */
static float cells_at(const float (*point)[3], int cells, float x, float y, float z) {
    int ix = (int)x, iy = (int)y, iz = (int)z, a, b, c;
    float best = 9.0f;
    for (a = -1; a <= 1; a++) for (b = -1; b <= 1; b++) for (c = -1; c <= 1; c++) {
        int gx = ix + a, gy = iy + b, gz = iz + c;
        const float *p = point[((gz + cells) % cells * cells + (gy + cells) % cells) * cells + (gx + cells) % cells];
        float dx = (float)gx + p[0] - x, dy = (float)gy + p[1] - y, dz = (float)gz + p[2] - z;
        float d = dx * dx + dy * dy + dz * dz;
        if (d < best) best = d;
    }
    best = 1.0f - sqrtf(best);
    return best > 0.0f ? best : 0.0f;
}

static float slope_at(int cells, u32 salt, int x, int y, int z, float dx, float dy, float dz) {
    u32 h = mix_bits((u32)((x + cells) % cells), (u32)((y + cells) % cells), (u32)((z + cells) % cells), salt);
    float a = (h & 1u) ? dx : -dx, b = (h & 2u) ? dy : -dy, c = (h & 4u) ? dz : -dz;
    switch ((h >> 3) % 3u) { case 0: return a + b; case 1: return b + c; default: return a + c; }
}

static float smooth_at(int cells, u32 salt, float x, float y, float z) {     /* gradient noise, -1..1 */
    int ix = (int)x, iy = (int)y, iz = (int)z, i;
    float fx = x - (float)ix, fy = y - (float)iy, fz = z - (float)iz, v[8];
    float ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy), uz = fz * fz * (3.0f - 2.0f * fz);
    for (i = 0; i < 8; i++) {
        int a = i & 1, b = i >> 1 & 1, c = i >> 2;
        v[i] = slope_at(cells, salt, ix + a, iy + b, iz + c, fx - (float)a, fy - (float)b, fz - (float)c);
    }
    for (i = 0; i < 4; i++) v[i] = v[2 * i] + (v[2 * i + 1] - v[2 * i]) * ux;
    v[0] += (v[1] - v[0]) * uy;
    v[2] += (v[3] - v[2]) * uy;
    return v[0] + (v[2] - v[0]) * uz;
}

static u8 byte_of(float v) { return (u8)(v <= 0.0f ? 0.0f : v >= 1.0f ? 255.0f : v * 255.0f + 0.5f); }

void ps2_cloud_noise(u8 *rgba) {
    static float point[4][16 * 16 * 16][3];
    static const int cells[4] = {4, 6, 11, 16};
    const int n = PS2_CLOUD_NOISE;
    int x, y, z, k;
    for (k = 0; k < 4; k++)
        for (x = 0; x < cells[k] * cells[k] * cells[k]; x++)
            for (y = 0; y < 3; y++)
                point[k][x][y] = (float)(mix_bits((u32)x, (u32)y, 7u, (u32)k + 1u) >> 8) / 16777216.0f;
    for (z = 0; z < n; z++) for (y = 0; y < n; y++) for (x = 0; x < n; x++) {
        float px = (float)x / (float)n, py = (float)y / (float)n, pz = (float)z / (float)n;
        float c[4], soft = 0.0f, size = 1.0f;
        for (k = 0; k < 4; k++)
            c[k] = cells_at((const float (*)[3])point[k], cells[k], px * (float)cells[k], py * (float)cells[k], pz * (float)cells[k]);
        for (k = 0; k < 3; k++, size *= 0.5f)
            soft += size * smooth_at(4 << k, 20u + (u32)k, px * (float)(4 << k), py * (float)(4 << k), pz * (float)(4 << k));
        soft = 0.5f + 0.45f * soft;
        *rgba++ = byte_of(0.45f * soft + 0.40f * c[0] + 0.25f * c[1]);
        *rgba++ = byte_of(c[1]);
        *rgba++ = byte_of(c[2]);
        *rgba++ = byte_of(c[3]);
    }
}
