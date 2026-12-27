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

int ps2_flame_box(const ps2_flame *f, double fx, double fy, double cx, double cy, float w, float h, float box[4]) {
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
        double to = end ? f->lip + 8.0 * f->radius : f->lip - 0.3 * f->radius, wide = 1.3 * f->radius;
        for (k = 0; k < 8; k++) {
            double a = k * 0.78539816, p[3], x, y;
            for (c = 0; c < 3; c++)
                p[c] = f->at[c] + to * f->along[c] + wide * 1.09 * (cos(a) * side[0][c] + sin(a) * side[1][c]);
            if (p[2] < 0.5) {           /* beside the camera, or behind it */
                box[0] = box[1] = 0.0f;
                box[2] = w;
                box[3] = h;
                return f->at[2] + (f->lip + 8.0 * f->radius) * f->along[2] > 0.5 || f->at[2] > 0.5;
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
