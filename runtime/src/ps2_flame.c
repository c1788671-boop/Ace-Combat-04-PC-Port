#include "ps2_flame.h"

#include <math.h>
#include <string.h>

#define UNITS 4.92              /* game units in a metre */
#define EFFECTS 0x4106B4u       /* a pointer to all of the game's effects */
#define RECORDS 0x22C30u        /* so far on from there: 8 afterburners of 64 bytes, then a bit for each that is in use */
#define KINDS 0x2B8530u         /* a pointer to what they are like, 48 bytes for each type of aircraft */
#define FULL 491.0              /* what the last four strengths of one add up to at full power */

static u32 word_at(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static float float_at(const u8 *p) { float v; memcpy(&v, p, 4); return v; }

/* func_001E43D8 fills a record, func_001E45C8 moves it on by a step, func_001E4798 draws it. */
void ps2_flame_read(const u8 *ram, ps2_flame_world *w) {
    const u32 effects = ram ? word_at(ram + EFFECTS) : 0u, kinds = ram ? word_at(ram + KINDS) : 0u;
    u32 i, k;
    memset(w, 0, sizeof *w);
    if (effects < 0x100000u || effects > 0x1F00000u || kinds < 0x100000u || kinds > 0x1FF0000u) return;
    for (i = 0; i < PS2_FLAME_MOST; i++) {
        const u8 *r = ram + effects + RECORDS + 64u * i, *kind = ram + kinds + 48u * r[0x38];
        const float far = float_at(kind + 0x0C), half = float_at(kind + 0x14);
        ps2_flame_engine *e = &w->engine[i];
        float v[7];
        double all = 0.0, ca, sa, cb, sb, cc, sc;
        if (!(word_at(ram + effects + RECORDS + 64u * PS2_FLAME_MOST) >> i & 1u) || kind[0x10] || !(far >= 1.0f && far < 32.0f) || !(half > 0.1f && half < 20.0f)) continue;
        for (k = 0; k < 7u; k++) v[k] = float_at(r + 4u * k);
        for (k = 0; k < 7u; k++) if (!isfinite(v[k]) || fabsf(v[k]) > 4e6f) break;
        if (k < 7u) continue;
        e->puffs = (u32)far;
        e->type = r[0x38];
        e->at[0] = v[0] / UNITS;        /* the game has x east, y down, z north */
        e->at[1] = v[2] / UNITS;
        e->at[2] = -v[1] / UNITS;
        ca = cos(v[4]); sa = sin(v[4]); cb = cos(v[5]); sb = sin(v[5]); cc = cos(v[6]); sc = sin(v[6]);
        e->back[0] = -sb * ca; e->back[1] = -cb * ca; e->back[2] = -sa;
        e->side[0] = cb * cc + sb * sa * sc; e->side[1] = -sb * cc + cb * sa * sc; e->side[2] = -ca * sc;
        e->half = half;
        e->step = far / 3.0f;
        for (k = 0; k < 4u; k++) all += (s32)word_at(r + 0x28 + 4u * k);
        e->strength = (float)fmin(fmax(kind[3] / 96.0 * all / FULL, 0.0), 1.0);
        e->glow = fminf(float_at(r + 0x24) * float_at(r + 0x24), 1.0f);
    }
}

void ps2_flame_between(const ps2_flame_world *a, const ps2_flame_world *b, double t, ps2_flame_world *w) {
    u32 i;
    int j, k;
    *w = *a;
    for (i = 0; i < PS2_FLAME_MOST; i++) {
        ps2_flame_engine *e = &w->engine[i];
        const ps2_flame_engine *to = &b->engine[i];
        if (!e->puffs || !to->puffs || e->type != to->type) continue;
        for (j = 0; j < 3; j++) {
            double *from = j == 0 ? e->at : j == 1 ? e->back : e->side, len = 1.0;
            const double *on = j == 0 ? to->at : j == 1 ? to->back : to->side;
            for (k = 0; k < 3; k++) from[k] += t * (on[k] - from[k]);
            if (j) len = sqrt(from[0] * from[0] + from[1] * from[1] + from[2] * from[2]);
            for (k = 0; k < 3; k++) from[k] /= fmax(len, 1e-9);
        }
        e->strength += (float)t * (to->strength - e->strength);
        e->glow += (float)t * (to->glow - e->glow);
    }
}

int ps2_flame_seen(const ps2_flame_engine *e, const ps2_cloud_camera *cam, ps2_flame *f) {
    int i, k;
    if (!e->puffs || !cam->ok) return 0;
    for (k = 0; k < 3; k++) {
        const double *axis = k == 0 ? cam->right : k == 1 ? cam->down : cam->ahead;
        double at = 0.0, along = 0.0, side = 0.0;
        for (i = 0; i < 3; i++) {
            at += axis[i] * (e->at[i] - cam->at[i]) * UNITS;
            along += axis[i] * e->back[i];
            side += axis[i] * e->side[i];
        }
        f->at[k] = (float)at;
        f->along[k] = (float)along;
        f->side[k] = (float)side;
    }
    f->radius = 1.06f * e->half;        /* the disc fills the nozzle */
    f->lip = 1.29f * e->step;
    f->strength = e->strength;
    f->glow = e->glow;
    f->high = f->tip = 0.0f;
    return 1;
}

int ps2_flame_sprite(const ps2_flame_engine *e, const ps2_flame *f, const float at[3], int disc, double slack) {
    double d[3], back = 0.0, off = 0.0;
    int k, n;
    for (k = 0; k < 3; k++) back += (d[k] = at[k] - f->at[k]) * f->along[k];
    n = disc ? 0 : (int)floor(back / e->step + 0.5);
    if (!disc && (n < 1 || n > (int)e->puffs)) return -1;
    for (k = 0; k < 3; k++) off += (d[k] - n * e->step * f->along[k]) * (d[k] - n * e->step * f->along[k]);
    return sqrt(off) < 0.35 * e->step + slack * fabs(f->at[2]) ? n : -1;
}

int ps2_flame_nozzle(ps2_flame *f, const float (*at)[3], u32 n, double slack) {
    enum { ALONG = 40, ACROSS = 14 };           /* cells: so far behind the disc, so far from the axis */
    static struct { u32 sides, n; double t, r; } cell[ALONG + 1][ACROSS + 1];
    const double loose = slack * f->at[2], step = 0.3 + 3.0 * loose, first = 0.75 * f->radius;
    double u[3], w[3], len;
    u32 i;
    int c, k, l, a, b;
    c = fabs(f->along[0]) < 0.6 ? 0 : 1;        /* two directions across */
    u[c] = 0.0;
    u[1 - c] = f->along[2];
    u[2] = -f->along[1 - c];
    len = sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (k = 0; k < 3; k++) u[k] /= fmax(len, 1e-9);
    w[0] = f->along[1] * u[2] - f->along[2] * u[1];
    w[1] = f->along[2] * u[0] - f->along[0] * u[2];
    w[2] = f->along[0] * u[1] - f->along[1] * u[0];
    memset(cell, 0, sizeof cell);
    for (i = 0; i < n; i++) {
        double q[3], t = 0.0, x = 0.0, y = 0.0, r;
        for (k = 0; k < 3; k++) {
            q[k] = at[i][k] - f->at[k];
            t += q[k] * f->along[k];
            x += q[k] * u[k];
            y += q[k] * w[k];
        }
        r = sqrt(x * x + y * y);
        if (!(t > 0.3 * f->radius && r > first && r < 2.2 * f->radius)) continue;
        a = (int)(t / step);
        b = (int)(log(r / first) / (0.08 + loose / f->radius));
        if (a >= ALONG || b >= ACROSS) continue;
        cell[a][b].sides |= 1u << (u32)((atan2(y, x) + 3.1415927) / 6.2831854 * 11.999);
        cell[a][b].n++;
        cell[a][b].t += t;
        cell[a][b].r += r;
    }
    for (a = ALONG - 1; a >= 0; a--) for (b = 0; b < ACROSS; b++) {
        u32 sides = 0, sum = 0;
        double t = 0.0, r = 0.0;
        for (k = 0; k < 2; k++) for (l = 0; l < 2; l++) {       /* it may lie across a line between them */
            if (!cell[a + k][b + l].n) continue;
            sides |= cell[a + k][b + l].sides;
            sum += cell[a + k][b + l].n;
            t += cell[a + k][b + l].t;
            r += cell[a + k][b + l].r;
        }
        for (k = 0, l = 0; k < 12; k++) l += (int)(sides >> k & 1u);
        if (l < 8) continue;
        f->lip = (float)(t / sum);
        f->radius = (float)(r / sum);
        return 1;
    }
    return 0;
}

/* Where a plane cuts the triangles.  q: their corners, across, up and backwards from the disc; c: which of these is `at` in
   that plane; from, to: the other two of the two ends. */
static int cut(const double q[3][3], int c, double at, double from[2], double to[2]) {
    const int a = c == 0 ? 1 : 0, b = c == 2 ? 1 : 2;
    int i, n = 0;
    for (i = 0; i < 3; i++) {
        const double *p = q[i], *r = q[(i + 1) % 3];
        double k;
        if ((p[c] >= at) == (r[c] >= at)) continue;
        k = (at - p[c]) / (r[c] - p[c]);
        (n ? to : from)[0] = p[a] + k * (r[a] - p[a]);
        (n ? to : from)[1] = p[b] + k * (r[b] - p[b]);
        n++;
    }
    return n == 2;
}

enum { PLACES = 160 };          /* so many places behind the disc, that far apart */
static const double PLACE = 0.1;

/* How far the skin is from the axis there, on both sides, in a plane beside the axis. */
static void walls(const double (*q)[3][3], u32 n, int c, double at, float out[2][PLACES]) {
    double a[2], b[2];
    u32 i;
    int k;
    for (k = 0; k < PLACES; k++) out[0][k] = out[1][k] = 1e9f;
    for (i = 0; i < n; i++) {
        if (!cut(q[i], c, at, a, b) || fabs(b[1] - a[1]) < 1e-6) continue;
        for (k = (int)fmax(ceil(fmin(a[1], b[1]) / PLACE), 0.0); k < PLACES && k * PLACE <= fmax(a[1], b[1]); k++) {
            const double v = a[0] + (k * PLACE - a[1]) / (b[1] - a[1]) * (b[0] - a[0]);
            float *it = &out[v < 0.0][k];
            if (fabs(v) < *it) *it = (float)fabs(v);
        }
    }
}

/* From this place on backwards: the last one where there is a wall on both sides that is about that far from the axis. */
static int ends(float side[2][PLACES], int k, double far) {
    int last = -1, gap = 0;
    for (; k < PLACES && gap < 3; k++) {
        if (fabs(side[0][k] - far) < 0.25 * far && fabs(side[1][k] - far) < 0.25 * far) last = k, gap = 0;
        else gap++;
    }
    return last;
}

int ps2_flame_flat(ps2_flame *f, const float (*at)[3], u32 n) {
    enum { MOST = 2048 };
    static double q[MOST][3][3];
    static float up[2][PLACES], across[2][PLACES], edge[2][PLACES];
    double u[3], w[3], side[3], len, near = 1e30, turned = 0.0, wide, high, sides = 0.0;
    u32 i, m = 0;
    int c, k, l, end, way;
    c = fabs(f->along[0]) < 0.6 ? 0 : 1;        /* two directions across, any for now */
    u[c] = 0.0;
    u[1 - c] = f->along[2];
    u[2] = -f->along[1 - c];
    len = sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]);
    for (k = 0; k < 3; k++) u[k] /= fmax(len, 1e-9);
    w[0] = f->along[1] * u[2] - f->along[2] * u[1];
    w[1] = f->along[2] * u[0] - f->along[0] * u[2];
    w[2] = f->along[0] * u[1] - f->along[1] * u[0];
    for (i = 0; i + 2 < n && m < MOST; i += 3) {
        double back = -1e9, ahead = 1e9;
        for (l = 0; l < 3; l++) {
            q[m][l][0] = q[m][l][1] = q[m][l][2] = 0.0;
            for (k = 0; k < 3; k++) {
                const double d = at[i + (u32)l][k] - f->at[k];
                q[m][l][0] += d * u[k];
                q[m][l][1] += d * w[k];
                q[m][l][2] += d * f->along[k];
            }
            back = fmax(back, q[m][l][2]);
            ahead = fmin(ahead, q[m][l][2]);
        }
        m += back > 0.0 && ahead < PLACES * PLACE;
    }
    /* up is where the nearest wall is, as far behind the disc as that is wide */
    for (i = 0; i < m; i++) {
        double a[2], b[2], d[2], t, x, y;
        if (!cut(q[i], 2, f->radius, a, b)) continue;
        d[0] = b[0] - a[0];
        d[1] = b[1] - a[1];
        t = d[0] * d[0] + d[1] * d[1];
        if (t < 1e-9) continue;
        t = fmin(fmax(-(a[0] * d[0] + a[1] * d[1]) / t, 0.0), 1.0);
        x = a[0] + t * d[0];
        y = a[1] + t * d[1];
        if (hypot(x, y) < near) near = hypot(x, y), turned = atan2(x, y);
    }
    if (near > 1.2 * f->radius || near < 0.1 * f->radius) return 0;     /* the game's disc is a third smaller from the side */
    {   const double s = sin(turned), o = cos(turned);
        for (i = 0; i < m; i++) for (l = 0; l < 3; l++) {
            const double x = q[i][l][0], y = q[i][l][1];
            q[i][l][0] = x * o - y * s;
            q[i][l][1] = x * s + y * o;
        }
        for (k = 0; k < 3; k++) side[k] = u[k] * o - w[k] * s;
    }
    k = (int)(f->radius / PLACE);
    walls((const double (*)[3][3])q, m, 0, 0.02 * f->radius, up);
    walls((const double (*)[3][3])q, m, 1, 0.02 * f->radius, across);
    if (!(fabs(up[0][k] - up[1][k]) < 0.25 * near) || !(across[0][k] < 1e6f && across[1][k] < 1e6f)) return 0;
    high = 0.5 * (up[0][k] + up[1][k]);
    wide = 0.5 * (across[0][k] + across[1][k]);
    if (high > 0.7 * wide || wide > 2.4 * f->radius || fabs(across[0][k] - across[1][k]) > 0.25 * wide) return 0;
    if ((end = ends(up, k, high)) < 0) return 0;
    for (way = -1; way < 2; way += 2) {         /* its flaps are flat, and may be pointed */
        walls((const double (*)[3][3])q, m, 0, way * 0.85 * wide, edge);
        if ((l = ends(edge, k, high)) < 0) return 0;
        sides += 0.5 * l * PLACE;
    }
    f->radius = (float)wide;
    f->high = (float)(0.5 * (up[0][end] + up[1][end]));
    f->lip = (float)(end * PLACE);
    f->tip = (float)fmax((f->lip - sides) / 0.85, 0.0);
    for (k = 0; k < 3; k++) f->side[k] = (float)side[k];
    return 1;
}

int ps2_flame_box(const ps2_flame *f, double fx, double fy, double cx, double cy, float w, float h, float box[4]) {
    const double reach = f->high > 0.0f ? 10.4 : 8.0;
    double side[2][3], len;
    int end, k, c;
    /* two directions across */
    c = fabs(f->along[0]) < 0.6 ? 0 : 1;
    side[0][0] = c == 0 ? 0.0 : f->along[2];
    side[0][1] = c == 0 ? f->along[2] : 0.0;
    side[0][2] = c == 0 ? -f->along[1] : -f->along[0];
    len = sqrt(side[0][0] * side[0][0] + side[0][1] * side[0][1] + side[0][2] * side[0][2]);
    for (k = 0; k < 3; k++) side[0][k] /= len > 1e-9 ? len : 1.0;
    side[1][0] = f->along[1] * side[0][2] - f->along[2] * side[0][1];
    side[1][1] = f->along[2] * side[0][0] - f->along[0] * side[0][2];
    side[1][2] = f->along[0] * side[0][1] - f->along[1] * side[0][0];
    box[0] = box[1] = 1e9f;
    box[2] = box[3] = -1e9f;
    for (end = 0; end < 2; end++) {
        double to = end ? f->lip + reach * f->radius : f->lip - 0.3 * f->radius - f->tip, wide = 1.3 * f->radius;
        for (k = 0; k < 8; k++) {
            double a = k * 0.78539816, p[3], x, y;
            for (c = 0; c < 3; c++)
                p[c] = f->at[c] + to * f->along[c] + wide * 1.09 * (cos(a) * side[0][c] + sin(a) * side[1][c]);
            if (p[2] < 0.5) {           /* beside the camera, or behind it */
                box[0] = box[1] = 0.0f;
                box[2] = w;
                box[3] = h;
                return f->at[2] + (f->lip + reach * f->radius) * f->along[2] > 0.5 || f->at[2] > 0.5;
            }
            x = cx + fx * p[0] / p[2];
            y = cy + fy * p[1] / p[2];
            box[0] = fminf(box[0], (float)x);
            box[1] = fminf(box[1], (float)y);
            box[2] = fmaxf(box[2], (float)x);
            box[3] = fmaxf(box[3], (float)y);
        }
    }
    box[0] = fmaxf(box[0] - 1.0f, 0.0f);
    box[1] = fmaxf(box[1] - 1.0f, 0.0f);
    box[2] = fminf(box[2] + 1.0f, w);
    box[3] = fminf(box[3] + 1.0f, h);
    return box[0] < box[2] && box[1] < box[3];
}
