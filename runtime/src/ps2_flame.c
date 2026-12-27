#include "ps2_flame.h"

#include <math.h>
#include <string.h>

static double apart(const float *a, const float *b) {
    double x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrt(x * x + y * y + z * z);
}

static double middle(double *v, u32 n) {
    u32 i, k;
    for (i = 1; i < n; i++) for (k = i; k && v[k] < v[k - 1]; k--) {
        double t = v[k];
        v[k] = v[k - 1];
        v[k - 1] = t;
    }
    return v[n / 2];
}

u32 ps2_flame_find(const ps2_flame_sprite *disc, u32 discs, const ps2_flame_sprite *puff, u32 puffs,
                   double slack, ps2_flame *out, u8 *used, u32 *from) {
    /* how strong each of the seven is with the engine at full power; on the F-4E they are a third stronger */
    static const double full[PS2_FLAME_PUFFS] = { 0.361, 0.263, 0.234, 0.184, 0.163, 0.090, 0.076 };
    u32 i, k, n = 0;
    memset(used, 0, puffs);
    for (i = 0; i < discs && n < PS2_FLAME_MOST; i++) {
        ps2_flame *f = &out[n];
        double near = 1e30, step[3], size, strong[PS2_FLAME_PUFFS], loose = slack * disc[i].at[2];
        u32 first = puffs, found = 0;
        int c;
        for (k = 0; k < puffs; k++) {
            double d = apart(puff[k].at, disc[i].at);
            if (!used[k] && d > 0.01 && d < near) { near = d; first = k; }
        }
        if (first == puffs || near > 4.0 * disc[i].half + loose) continue;
        for (c = 0; c < 3; c++) step[c] = puff[first].at[c] - disc[i].at[c];
        for (c = 0; c < PS2_FLAME_PUFFS; c++) {     /* the others follow it at the same distance */
            float want[3] = { (float)(disc[i].at[0] + (c + 1) * step[0]), (float)(disc[i].at[1] + (c + 1) * step[1]),
                              (float)(disc[i].at[2] + (c + 1) * step[2]) };
            double best = 0.35 * near + loose;
            u32 it = puffs;
            for (k = 0; k < puffs; k++) {
                double d = apart(puff[k].at, want);
                if (!used[k] && d < best) { best = d; it = k; }
            }
            if (it == puffs) break;
            used[it] = 1;
            strong[found++] = puff[it].alpha / full[c];
            step[0] = (puff[it].at[0] - disc[i].at[0]) / (c + 1);       /* better known the further it is */
            step[1] = (puff[it].at[1] - disc[i].at[1]) / (c + 1);
            step[2] = (puff[it].at[2] - disc[i].at[2]) / (c + 1);
        }
        size = sqrt(step[0] * step[0] + step[1] * step[1] + step[2] * step[2]);
        for (c = 0; c < 3; c++) {
            f->at[c] = disc[i].at[c];
            f->along[c] = (float)(step[c] / fmax(size, 1e-6));
        }
        f->radius = 1.06f * disc[i].half;       /* the disc fills the nozzle */
        f->lip = (float)(1.29 * size);
        f->strength = (float)fmin(middle(strong, found), 1.0);
        f->glow = disc[i].alpha;
        f->high = f->tip = f->side[0] = f->side[1] = f->side[2] = 0.0f;
        from[n++] = i;
    }
    return n;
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
