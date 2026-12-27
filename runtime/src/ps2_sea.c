#include "ps2_sea.h"

#include <math.h>
#include <string.h>

#define UNITS_PER_MAP 131072.0   /* game units from one repeat of the map positions to the next */
#define UNITS_PER_METRE 4.92     /* 10006 units up at the 6666 ft the HUD shows */

/* a * x = b for a symmetric or general 3x3 matrix; 0 if it has no solution */
static int solve3(double a[3][3], const double b[3], double x[3]) {
    double c00 = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    double c01 = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    double c02 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    double det = a[0][0] * c00 + a[0][1] * c01 + a[0][2] * c02;
    double size = (fabs(a[0][0]) + fabs(a[0][1]) + fabs(a[0][2]))
                * (fabs(a[1][0]) + fabs(a[1][1]) + fabs(a[1][2]))
                * (fabs(a[2][0]) + fabs(a[2][1]) + fabs(a[2][2]));
    if (!(fabs(det) > size * 1e-13)) return 0;
    x[0] = (b[0] * c00 + b[1] * (a[0][2] * a[2][1] - a[0][1] * a[2][2])
            + b[2] * (a[0][1] * a[1][2] - a[0][2] * a[1][1])) / det;
    x[1] = (b[0] * c01 + b[1] * (a[0][0] * a[2][2] - a[0][2] * a[2][0])
            + b[2] * (a[0][2] * a[1][0] - a[0][0] * a[1][2])) / det;
    x[2] = (b[0] * c02 + b[1] * (a[0][1] * a[2][0] - a[0][0] * a[2][1])
            + b[2] * (a[0][0] * a[1][1] - a[0][1] * a[1][0])) / det;
    return 1;
}

static double dot3(const double *a, const double *b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* On a flat surface 1/distance is a plane over the screen.  A vertex is on it
   within the 1/16 pixel the game rounds positions to. */
static int on_plane(const double k[3], double slope, double x, double y, double q) {
    return fabs(k[0] * x + k[1] * y + k[2] - q) < slope * 0.12 + 1e-4 * q;
}

static u32 plane_points(const ps2_sea_point *p, u32 n, u32 step, double cx, double cy,
                        const double k[3]) {
    double slope = hypot(k[0], k[1]);
    u32 i, count = 0;
    for (i = 0; i < n; i += step)
        count += (u32)on_plane(k, slope, p[i].x - cx, p[i].y - cy, p[i].q);
    return count;
}

static int plane_fit(const ps2_sea_point *p, u32 n, u32 step, double cx, double cy,
                     const double k[3], double fit[3]) {
    double m[3][3] = {{0}}, r[3] = {0}, slope = hypot(k[0], k[1]);
    u32 i;
    int a, b;
    for (i = 0; i < n; i += step) {
        double e[3] = { p[i].x - cx, p[i].y - cy, 1.0 };
        if (!on_plane(k, slope, e[0], e[1], p[i].q)) continue;
        for (a = 0; a < 3; a++) {
            for (b = 0; b < 3; b++) m[a][b] += e[a] * e[b];
            r[a] += e[a] * p[i].q;
        }
    }
    return solve3(m, r, fit);
}

int ps2_sea_solve(const ps2_sea_point *p, u32 n, float w, float h, float aspect,
                  ps2_sea_camera *cam, ps2_sea_uniform *u) {
    static double last_at[2];
    double best[3] = {0, 0, 0}, m[3][3], rhs[3][3], map[3][3], inv[3][3], ref_u = 0, ref_v = 0;
    double cx = w * 0.5, cy = h * 0.5, near_q = 0.0;
    u32 seed = 12345u, step, tries, i, most = 0, used = 0;
    int a, b;
    memset(cam, 0, sizeof *cam);
    u->eye[3] = 0.0f;
    if (n < 30u || !(w > 0.0f) || !(h > 0.0f)) return 0;
    step = n > 400u ? n / 400u : 1u;
    for (tries = 0; tries < 80u; tries++) {
        const ps2_sea_point *v[3];
        double k[3], q[3];
        u32 count;
        for (a = 0; a < 3; a++) {
            seed = seed * 1664525u + 1013904223u;
            v[a] = &p[(seed >> 8) % n];
            m[a][0] = v[a]->x - cx;
            m[a][1] = v[a]->y - cy;
            m[a][2] = 1.0;
            q[a] = v[a]->q;
        }
        if (!solve3(m, q, k)) continue;
        count = plane_points(p, n, step, cx, cy, k);
        /* Three vertices close together, as they are near the horizon, give a
           rough plane.  Fit it to all that agree until no more join. */
        for (a = 0; a < 6 && count >= 12u && count > most / 4u; a++) {
            double better[3];
            u32 more;
            if (!plane_fit(p, n, step, cx, cy, k, better)) break;
            more = plane_points(p, n, step, cx, cy, better);
            if (more <= count) break;
            count = more;
            memcpy(k, better, sizeof k);
        }
        if (count > most) { most = count; memcpy(best, k, sizeof best); }
        if (most > n / step * 9u / 10u) break;
    }
    if (most * step < 24u || most * step < n / 5u) return 0;

    {   double slope = hypot(best[0], best[1]);
        double ref_x = 0, ref_y = 0, reach;
        int known = 0;
        for (i = 0; i < n; i++)
            if (p[i].q > near_q && on_plane(best, slope, p[i].x - cx, p[i].y - cy, p[i].q)) {
                near_q = p[i].q;
                ref_u = p[i].s / p[i].q;
                ref_v = p[i].t / p[i].q;
                ref_x = p[i].x;
                ref_y = p[i].y;
            }
        if (!(near_q > 0.0)) return 0;
        /* Map positions are only known up to whole numbers.  Settle those around
           the nearest vertex, then twice as far out by where that puts them. */
        for (reach = w / 16.0; ; reach *= 2.0) {
            memset(m, 0, sizeof m);
            memset(rhs, 0, sizeof rhs);
            used = 0;
            for (i = 0; i < n; i++) {
                double e[3], g[3], q = p[i].q, at_u = ref_u, at_v = ref_v;
                e[0] = p[i].x - cx;
                e[1] = p[i].y - cy;
                e[2] = 1.0;
                if (fabs(p[i].x - ref_x) > reach || fabs(p[i].y - ref_y) > reach) continue;
                if (!on_plane(best, slope, e[0], e[1], q)) continue;
                if (known) {
                    at_u = dot3(map[0], e) / q;
                    at_v = dot3(map[1], e) / q;
                }
                g[0] = p[i].s / q;
                g[1] = p[i].t / q;
                g[0] -= floor(g[0] - at_u + 0.5);
                g[1] -= floor(g[1] - at_v + 0.5);
                g[0] *= q;
                g[1] *= q;
                g[2] = q;
                for (a = 0; a < 3; a++) {
                    for (b = 0; b < 3; b++) m[a][b] += e[a] * e[b];
                    for (b = 0; b < 3; b++) rhs[b][a] += e[a] * g[b];
                }
                used++;
            }
            if (used >= 12u) {
                for (known = 1, a = 0; a < 3; a++) known &= solve3(m, rhs[a], map[a]);
            }
            if (reach > 4.0 * w) break;
        }
        if (!known) return 0;
    }

    /* map: screen -> (s, t, q).  Its inverse takes a place on the map to the
       screen; with the focal length known its columns are the two directions
       of the map and the way to its origin, seen from the camera. */
    for (b = 0; b < 3; b++) {
        double unit[3] = {0, 0, 0}, col[3];
        double scaled[3][3];
        unit[b] = 1.0;
        for (a = 0; a < 3; a++) for (int c = 0; c < 3; c++) scaled[a][c] = map[a][c];
        if (!solve3(scaled, unit, col)) return 0;
        for (a = 0; a < 3; a++) inv[a][b] = col[a];
    }
    {
        double shape = aspect * h / w, k, focal, len, U[3], V[3], P[3], N[3], at[2], up, units, metres;
        double m0, m1, n0, n1;
        for (b = 0; b < 3; b++) inv[0][b] *= shape;
        /* The two directions are one map unit long.  With that length known the
           focal length follows even in a long zoom... */
        k = (2.0 * UNITS_PER_MAP * UNITS_PER_MAP - inv[2][0] * inv[2][0] - inv[2][1] * inv[2][1])
          / (inv[0][0] * inv[0][0] + inv[1][0] * inv[1][0] + inv[0][1] * inv[0][1] + inv[1][1] * inv[1][1]);
        /* ...otherwise from their being at right angles and equally long. */
        m0 = inv[0][0] * inv[0][1] + inv[1][0] * inv[1][1];
        n0 = inv[2][0] * inv[2][1];
        m1 = inv[0][0] * inv[0][0] + inv[1][0] * inv[1][0]
           - inv[0][1] * inv[0][1] - inv[1][1] * inv[1][1];
        n1 = inv[2][0] * inv[2][0] - inv[2][1] * inv[2][1];
        if (!(k > 0.0) || hypot(k * m0 + n0, k * m1 + n1) > 0.05 * UNITS_PER_MAP * UNITS_PER_MAP)
            k = -(m0 * n0 + m1 * n1) / (m0 * m0 + m1 * m1);
        focal = k > 0.0 ? 1.0 / sqrt(k) : 0.0;
        if (!(focal > 100.0 && focal < 50000.0)) return 0;
        for (b = 0; b < 3; b++) { inv[0][b] /= focal; inv[1][b] /= focal; }
        for (a = 0; a < 3; a++) { U[a] = inv[a][0]; V[a] = inv[a][1]; P[a] = inv[a][2]; }
        units = sqrt(dot3(U, U));
        len = sqrt(dot3(V, V));
        if (!(units > 0.0) || fabs(len / units - 1.0) > 0.05) return 0;
        for (a = 0; a < 3; a++) { U[a] /= units; V[a] /= len; }
        N[0] = U[1] * V[2] - U[2] * V[1];
        N[1] = U[2] * V[0] - U[0] * V[2];
        N[2] = U[0] * V[1] - U[1] * V[0];
        up = -dot3(N, P);
        if (up < 0.0) { up = -up; for (a = 0; a < 3; a++) N[a] = -N[a]; }
        at[0] = -dot3(U, P) / units;
        at[1] = -dot3(V, P) / units;
        /* the measured scale varies by a hair, which would make the waves swim */
        {   double whole = 1024.0 * floor(units / 1024.0 + 0.5);
            if (whole >= 1024.0) units = whole;
        }
        metres = units / UNITS_PER_METRE;
        for (b = 0; b < 3; b++) {
            map[0][b] = (map[0][b] - at[0] * map[2][b]) * metres;
            map[1][b] = (map[1][b] - at[1] * map[2][b]) * metres;
        }
        for (a = 0; a < 3; a++) {
            float *row = a == 0 ? u->px : a == 1 ? u->py : u->pq;
            row[0] = (float)map[a][0];
            row[1] = (float)map[a][1];
            row[2] = (float)(map[a][2] - map[a][0] * cx - map[a][1] * cy);   /* from the corner again */
        }
        for (b = 0; b < 2; b++) {
            at[b] -= floor(at[b] - last_at[b] + 0.5);    /* no jump where the map repeats */
            last_at[b] = at[b];
            u->eye[b] = (float)(at[b] * metres);
        }
        u->eye[2] = (float)(up / UNITS_PER_METRE);
        u->eye[3] = 1.0f;
        cam->ok = 1;
        cam->focal = focal;
        cam->units = units;
        cam->height = up / UNITS_PER_METRE;
        memcpy(cam->up, N, sizeof N);
        memcpy(cam->east, U, sizeof U);
        memcpy(cam->north, V, sizeof V);
        cam->at[0] = u->eye[0];
        cam->at[1] = u->eye[1];
        cam->at[2] = cam->height;
        cam->pixel_shape = shape;
        cam->cx = cx;
        cam->cy = cy;
    }
    return (int)used;
}

static u8 haze_seen[PS2_SEA_HAZE];      /* which of its colours are the sky's */

int ps2_sea_sky(const ps2_sea_camera *cam, const ps2_sky_point *p, u32 n,
                 ps2_sea_uniform *u) {
    static float kept[3][3];
    static int known[3], missing;
    double sum[3][3] = {{0}}, weight[3] = {0};
    double low = 1.0;
    const float *below = NULL, *above = NULL;   /* the sky's corners next to the height of the horizon's colour */
    double under = -1.0, over = 1.0;
    const double level = 0.05;
    u32 i;
    int k, c, pass;
    missing = cam->ok ? 0 : missing + 1;
    if (missing > 30) { memset(known, 0, sizeof known); memset(haze_seen, 0, sizeof haze_seen); }
    if (!cam->ok) return 0;
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < n; i++) {
            double d[3], up, w;
            const float *rgb = &p[i].r;
            d[0] = (p[i].x - cam->cx) * cam->pixel_shape / cam->focal;
            d[1] = (p[i].y - cam->cy) / cam->focal;
            d[2] = 1.0;
            up = dot3(d, cam->up) / sqrt(dot3(d, d));
            if (pass == 0) {
                if (up < low) low = up;
                if (up <= level && up > under) { under = up; below = rgb; }
                if (up > level && up < over) { over = up; above = rgb; }
            } else if (up > 0.2) {
                /* sea.glsl blends from the horizon to 45 degrees up; extend what is seen of it */
                w = up / 0.7071 < 1.0 ? up / 0.7071 : 1.0;
                w = w * w * (3.0 - 2.0 * w);
                weight[1] += w;
                for (c = 0; c < 3; c++) sum[1][c] += rgb[c] - (1.0 - w) * sum[0][c];
            } else if (up < -0.3 && up < low + 0.05) {
                weight[2] += 1.0;
                for (c = 0; c < 3; c++) sum[2][c] += rgb[c];
            }
        }
        if (pass == 0) {        /* the corners lie in rings, a few degrees apart: between two, as the picture has it */
            const double part = below && above ? (level - under) / (over - under) : below ? 0.0 : 1.0;
            if ((below && above) || (below && under >= 0.0) || (above && over <= 0.1)) {
                for (c = 0; c < 3; c++) sum[0][c] = (below ? (1.0 - part) * below[c] : 0.0) + (above ? part * above[c] : 0.0);
                weight[0] = 1.0;
            } else if (known[0]) for (c = 0; c < 3; c++) sum[0][c] = kept[0][c];
            else return 0;
        }
    }
    for (k = 0; k < 3; k++) {
        if (weight[k] > 0.0) {
            for (c = 0; c < 3; c++) {
                double v = k ? sum[k][c] / weight[k] : sum[0][c];
                if (v < 0.0) v = 0.0;
                kept[k][c] = known[k] ? kept[k][c] + 0.05f * ((float)v - kept[k][c]) : (float)v;
            }
            known[k] = 1;
        } else if (!known[k]) {
            for (c = 0; c < 3; c++) kept[k][c] = kept[0][c] * (k == 1 ? 0.45f : 0.18f);
        }
    }
    memcpy(u->horizon, kept[0], sizeof kept[0]);
    memcpy(u->high, kept[1], sizeof kept[1]);
    memcpy(u->deep, kept[2], sizeof kept[2]);
    return 1;
}

void ps2_sea_haze(const ps2_sea_camera *cam, const ps2_sky_point *p, u32 n, ps2_sea_uniform *u) {
    /* The sky's corners lie in rings of one height and one colour each. */
    enum { FINE = 5, PLACES = PS2_SEA_HAZE * FINE + 200 };      /* 0.002 apart, and 0.2 more on both sides */
    static struct { double up, rgb[3], n; } ring[PLACES];
    static float kept[PS2_SEA_HAZE][3];
    const double low = -0.01 * PS2_SEA_HAZE_LOW - 0.2;
    int i, c, from, to;
    memset(ring, 0, sizeof ring);
    for (i = 0; i < (int)n; i++) {
        double d[3], up;
        int at;
        d[0] = (p[i].x - cam->cx) * cam->pixel_shape / cam->focal;
        d[1] = (p[i].y - cam->cy) / cam->focal;
        d[2] = 1.0;
        up = dot3(d, cam->up) / sqrt(dot3(d, d));
        at = (int)floor((up - low) / 0.002);
        if (at < 0 || at >= PLACES) continue;
        ring[at].up += up;
        ring[at].rgb[0] += p[i].r; ring[at].rgb[1] += p[i].g; ring[at].rgb[2] += p[i].b;
        ring[at].n += 1.0;
    }
    for (i = 0; i < PS2_SEA_HAZE; i++) {
        double up = 0.01 * (i - PS2_SEA_HAZE_LOW);
        int at = (int)floor((up - low) / 0.002);
        /* the rings right below and above */
        for (from = at; from >= 0 && !(ring[from].n > 0.0 && ring[from].up / ring[from].n <= up); from--) {}
        for (to = at; to < PLACES && !(ring[to].n > 0.0 && ring[to].up / ring[to].n >= up); to++) {}
        if (from >= 0 && to < PLACES) {
            double a = ring[from].up / ring[from].n, b = ring[to].up / ring[to].n, part = b > a ? (up - a) / (b - a) : 0.0;
            for (c = 0; c < 3; c++)
                kept[i][c] = (float)((1.0 - part) * ring[from].rgb[c] / ring[from].n + part * ring[to].rgb[c] / ring[to].n);
            haze_seen[i] = 1;
        } else if (!haze_seen[i]) {
            double w = up > 0.0 ? up / 0.7071 : up / -0.17;
            const float *other = up > 0.0 ? u->high : u->fog;
            w = w < 1.0 ? w * w * (3.0 - 2.0 * w) : 1.0;
            for (c = 0; c < 3; c++) kept[i][c] = (float)(u->horizon[c] + w * (other[c] - u->horizon[c]));
        }
        memcpy(u->haze[i], kept[i], sizeof kept[i]);
        u->haze[i][3] = 1.0f;
    }
}

int ps2_sea_glow(const u8 *rgba, u32 wide, float colour[3]) {
    u32 x, y, most = 0, at_x = 0, at_y = 0, edge = 0, n = 0;
    double sum[3] = {0}, high;
    int c;
    for (y = 0; y < 64u; y++)
        for (x = 0; x < 64u; x++) {
            const u8 *p = rgba + ((size_t)y * wide + x) * 4u;
            u32 light = (u32)p[0] + p[1] + p[2];
            if (light > most) { most = light; at_x = x; at_y = y; }
            if ((!x || !y || x == 63u || y == 63u) && light > edge) edge = light;
        }
    /* round and bright in the middle, dark all around */
    if (most < 24u || 3u * edge > most || at_x < 20u || at_x > 44u || at_y < 20u || at_y > 44u) return 0;
    for (y = 0; y < 64u; y++)
        for (x = 0; x < 64u; x++) {
            const u8 *p = rgba + ((size_t)y * wide + x) * 4u;
            u32 light = (u32)p[0] + p[1] + p[2];
            if (4u * light < most || 4u * light > 3u * most) continue;      /* the middle is white: it has lost its colour */
            for (c = 0; c < 3; c++) sum[c] += p[c];
            n++;
        }
    if (!n) return 0;
    high = fmax(sum[0], fmax(sum[1], sum[2]));
    /* the shader lays it on as 1 - exp(-colour): in the middle that is a little more than the game's own */
    for (c = 0; c < 3; c++) colour[c] = (float)(sum[c] / high * -log(1.0 - 0.92 * most / 765.0));
    return 1;
}

void ps2_sea_waves(double seconds, ps2_sea_uniform *u) {
    /* length in metres, angle to the wind in degrees, slope */
    static const float waves[PS2_SEA_WAVES][3] = {
        { 416.0f, -12.0f, 0.032f }, { 190.0f,  21.0f, 0.042f },
        {  88.0f, -31.0f, 0.058f }, {  41.0f,  14.0f, 0.074f },
        {  19.0f,  -5.0f, 0.075f }, {   9.0f,  37.0f, 0.075f },
        {   4.3f, -24.0f, 0.070f }, {   2.1f,  10.0f, 0.060f },
    };
    for (int i = 0; i < PS2_SEA_WAVES; i++) {
        double angle = (35.0 + waves[i][1]) * 3.14159265358979 / 180.0;
        double speed = sqrt(9.81 * waves[i][0] / 6.28318530717959);   /* deep water */
        u->wave[i][0] = (float)cos(angle);
        u->wave[i][1] = (float)sin(angle);
        u->wave[i][2] = 1.0f / waves[i][0];
        u->wave[i][3] = waves[i][2];
        u->drift[i][0] = (float)fmod(seconds * speed / waves[i][0], 4096.0);
        u->drift[i][1] = 0.0f;
    }
}
