/* Checks the camera solver of the modern sea (ps2_sea.c) against cameras we know:
   draws a made-up sea the way the game does, solves it, and compares. */
#include "ps2_sea.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAP 131072.0
#define METRE 4.92
#define RAD (3.14159265358979 / 180.0)
#define MOST 20000

static ps2_sea_point pts[MOST];
static u32 count;
static u32 seed = 1;

static double rnd(void) {
    seed = seed * 1664525u + 1013904223u;
    return (double)(seed >> 8) / 16777216.0;
}

typedef struct { double right[3], down[3], fwd[3], pos[3], focal, shape, w, h; } camera;

/* world axes: east, north, up */
static void aim(camera *c, double heading, double pitch, double roll) {
    double h = heading * RAD, p = pitch * RAD, r = roll * RAD;
    double f[3] = { sin(h) * cos(p), cos(h) * cos(p), sin(p) };
    double s[3] = { cos(h), -sin(h), 0.0 };
    double d[3] = { sin(h) * sin(p), cos(h) * sin(p), -cos(p) };
    for (int i = 0; i < 3; i++) {
        c->fwd[i] = f[i];
        c->right[i] = s[i] * cos(r) + d[i] * sin(r);
        c->down[i] = d[i] * cos(r) - s[i] * sin(r);
    }
}

static double along(const double *a, const double *b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* One vertex as the game gives it: position rounded to 1/16 pixel. */
static int put(const camera *c, double x, double y, double z, double shift_u, double shift_v) {
    double d[3] = { x - c->pos[0], y - c->pos[1], z - c->pos[2] };
    double far = along(d, c->fwd), sx, sy;
    if (far < 50.0 || count >= MOST) return 0;
    sx = c->w * 0.5 + c->focal / c->shape * along(d, c->right) / far;
    sy = c->h * 0.5 + c->focal * along(d, c->down) / far;
    if (sx < -200 || sx > c->w + 200 || sy < -200 || sy > c->h + 200) return 0;
    ps2_sea_point *p = &pts[count++];
    p->x = (float)(floor(sx * 16.0 + 0.5) / 16.0);
    p->y = (float)(floor(sy * 16.0 + 0.5) / 16.0);
    p->q = (float)(1.0 / far);
    p->s = (float)((x / MAP + shift_u) / far);
    p->t = (float)((y / MAP + shift_v) / far);
    return 1;
}

static void sea(const camera *c, double reach, double step, double land) {
    double x0 = floor(c->pos[0] / step) * step, y0 = floor(c->pos[1] / step) * step;
    count = 0;
    for (double y = -reach; y <= reach; y += step)
        for (double x = -reach; x <= reach; x += step) {
            double z = rnd() < land ? rnd() * 3000.0 + 60.0 : 0.0;
            /* each tile counts its map position from its own whole number */
            put(c, x0 + x, y0 + y, z, floor(rnd() * 3.0) - 1.0, floor(rnd() * 3.0) - 1.0);
        }
}

static double apart(double a, double b) { return fabs(a - b); }

int main(void) {
    static const double zooms[] = { 300, 533.2, 1200, 3000, 8000 };
    static const double pitches[] = { -80, -45, -20, -8, 0 };
    static const double heights[] = { 80, 600, 2034, 9000 };
    static const double lands[] = { 0.0, 0.4 };
    u32 solved = 0, seen = 0, wrong = 0;
    double worst_height = 0, worst_up = 0, worst_place = 0, worst_focal = 0;
    for (u32 z = 0; z < 5; z++) for (u32 p = 0; p < 5; p++) for (u32 a = 0; a < 4; a++)
    for (u32 l = 0; l < 2; l++) for (u32 turn = 0; turn < 4; turn++) {
        camera c;
        ps2_sea_camera got;
        ps2_sea_uniform u;
        double world_up[3] = { 0, 0, 1 }, up[3], bent, high, place = 0.0, f, reach;
        c.w = 640; c.h = 448; c.shape = turn & 1 ? 16.0 / 9.0 * 448 / 640 : 4.0 / 3.0 * 448 / 640;
        c.focal = zooms[z];
        c.pos[0] = rnd() * 6 * MAP; c.pos[1] = rnd() * 6 * MAP; c.pos[2] = heights[a] * METRE;
        aim(&c, turn * 97.0 + 13.0, pitches[p], turn == 2 ? 170.0 : turn * 33.0);
        /* the game's tiles are smaller near the camera */
        reach = 60000.0;
        sea(&c, reach, 1024.0, lands[l]);
        if (count < 200 || c.pos[2] / count > 100.0) continue;
        seen++;
        memset(&u, 0, sizeof u);
        if (!ps2_sea_solve(pts, count, 640, 448, (float)(c.shape * 640 / 448), &got, &u)) {
            printf("not solved: focal %.0f pitch %.0f height %.0f m land %.1f turn %u, %u points\n",
                   zooms[z], pitches[p], heights[a], lands[l], turn, count);
            continue;
        }
        solved++;
        up[0] = along(c.right, world_up);
        up[1] = along(c.down, world_up);
        up[2] = along(c.fwd, world_up);
        bent = acos(fmin(1.0, along(up, got.up))) / RAD;
        high = apart(got.height, heights[a]) / heights[a];
        f = apart(got.focal, c.focal) / c.focal;
        /* where the shader puts the sea under a pixel, against where it is, measured
           between two pixels because the map's origin is free */
        for (int k = 0; k < 40; k++) {
            double at[2][2], real[2][2], far = 0;
            int ok = 1;
            for (int e = 0; e < 2 && ok; e++) {
                double x = rnd() * 640, y = rnd() * 448, q, d[3], down;
                for (int i = 0; i < 3; i++)
                    d[i] = c.fwd[i] + c.right[i] * (x - 320) * c.shape / c.focal
                         + c.down[i] * (y - 224) / c.focal;
                down = -c.pos[2] / d[2];
                if (d[2] > -1e-3 || down > reach * 0.8) { ok = 0; break; }
                if (down > far) far = down;
                real[e][0] = d[0] * down / METRE;
                real[e][1] = d[1] * down / METRE;
                q = u.pq[0] * x + u.pq[1] * y + u.pq[2];
                at[e][0] = (u.px[0] * x + u.px[1] * y + u.px[2]) / q;
                at[e][1] = (u.py[0] * x + u.py[1] * y + u.py[2]) / q;
            }
            if (!ok) continue;
            double miss = hypot(at[1][0] - at[0][0] - real[1][0] + real[0][0],
                                at[1][1] - at[0][1] - real[1][1] + real[0][1]) * METRE / far;
            if (miss > place) place = miss;
        }
        if (bent > 0.3 || high > 0.02 || place > 0.02 || f > 0.02) {
            wrong++;
            printf("wrong: focal %.0f->%.1f pitch %.0f height %.0f->%.1f m land %.1f turn %u, "
                   "%u points: up off %.3f deg, places off %.4f\n", zooms[z], got.focal, pitches[p],
                   heights[a], got.height, lands[l], turn, count, bent, place);
        }
        worst_up = fmax(worst_up, bent);
        worst_height = fmax(worst_height, high);
        worst_place = fmax(worst_place, place);
        worst_focal = fmax(worst_focal, f);
    }

    /* Nothing flat to see: must say so, not guess. */
    count = 0;
    for (u32 i = 0; i < 3000; i++) {
        pts[i].x = (float)(rnd() * 640); pts[i].y = (float)(rnd() * 448);
        pts[i].q = (float)(1e-5 + rnd() * 1e-3);
        pts[i].s = (float)rnd() * pts[i].q; pts[i].t = (float)rnd() * pts[i].q;
    }
    {
        ps2_sea_camera got;
        ps2_sea_uniform u;
        if (ps2_sea_solve(pts, 3000, 640, 448, 4.0f / 3.0f, &got, &u) || u.eye[3] != 0.0f || got.ok) {
            printf("solved a cloud of random points\n");
            wrong++;
        }
        if (ps2_sea_solve(pts, 5, 640, 448, 4.0f / 3.0f, &got, &u) || u.eye[3] != 0.0f) {
            printf("solved five points\n");
            wrong++;
        }
    }
    /* Sky colours: from the sky, never made up, kept while only ground is in view, and forgotten once there
       is no scene any more. */
    {
        ps2_sea_camera level = { .ok = 1, .focal = 533.2, .units = MAP, .height = 2000.0, .up = { 0, -1, 0 },
                                 .pixel_shape = 1.0, .cx = 320, .cy = 224 };
        ps2_sky_point sky[448];
        ps2_sea_uniform u;
        memset(&u, 0, sizeof u);
        for (u32 i = 0; i < 448; i++)
            sky[i] = (ps2_sky_point){ 320, (float)i, 0.5f, 0.6f, 0.8f };
        if (ps2_sea_sky(&level, sky, 0, &u)) { printf("sky colours from nothing\n"); wrong++; }
        if (!ps2_sea_sky(&level, sky, 448, &u) || fabs(u.horizon[2] - 0.8) > 0.01) {
            printf("sky colours not taken over\n"); wrong++;
        }
        for (u32 i = 0; i < 40; i++) ps2_sea_sky(&level, sky, 0, &u);
        if (!ps2_sea_sky(&level, sky, 0, &u) || fabs(u.horizon[2] - 0.8) > 0.01) { printf("sky colours lost over the ground\n"); wrong++; }
        {   /* the haze has the sky's colour at every angle: rings of one colour each, as the game has them */
            ps2_sky_point ring[40];
            for (u32 i = 0; i < 40; i++) {
                double up = -0.24 + 0.0163 * (i / 2), a = asin(up);
                ring[i] = (ps2_sky_point){ 320, (float)(224 - 533.2 * tan(a)), (float)(0.5 + up), (float)(0.4 - up), 0.7f };
            }
            ps2_sea_haze(&level, ring, 40, &u);
            for (int i = 0; i < PS2_SEA_HAZE - 25; i++) {
                double up = 0.01 * (i - PS2_SEA_HAZE_LOW);
                if (fabs(u.haze[i][0] - 0.5 - up) > 0.002 || fabs(u.haze[i][1] - 0.4 + up) > 0.002 || fabs(u.haze[i][2] - 0.7) > 0.002) {
                    printf("haze %.2f above the horizon: %.3f %.3f %.3f\n", up, u.haze[i][0], u.haze[i][1], u.haze[i][2]);
                    wrong++;
                }
            }
        }
        {   ps2_sea_camera none = { 0 };
            for (u32 i = 0; i < 40; i++) ps2_sea_sky(&none, sky, 0, &u);
        }
        if (ps2_sea_sky(&level, sky + 440, 8, &u)) { printf("old sky colours kept\n"); wrong++; }
    }
    {   /* the game's picture of the sun's reflection: 64 x 64 pixels at the start of a wider texture */
        enum { WIDE = 256 };
        static u8 rgba[WIDE * 64 * 4];
        const struct { int at, high, edge, is; } glow[] = { { 32, 255, 0, 1 }, { 32, 84, 0, 1 }, { 32, 6, 0, 0 }, { 32, 200, 90, 0 }, { 10, 255, 0, 0 } };
        for (u32 i = 0; i < sizeof glow / sizeof *glow; i++) {
            float colour[3] = { -1.0f, -1.0f, -1.0f };
            const double most = (0.5 + 0.25 + 1.0) * glow[i].high;
            int is;
            memset(rgba, 255, sizeof rgba);         /* what lies beside it does not count */
            for (int y = 0; y < 64; y++) for (int x = 0; x < 64; x++) {
                const double far = sqrt((double)((x - glow[i].at) * (x - glow[i].at) + (y - 32) * (y - 32)));
                const double light = glow[i].edge + (glow[i].high - glow[i].edge) * fmax(0.0, 1.0 - far / 28.0);
                u8 *p = rgba + (y * WIDE + x) * 4;
                p[0] = (u8)(0.5 * light + 0.5); p[1] = (u8)(0.25 * light + 0.5); p[2] = (u8)(light + 0.5);
            }
            is = ps2_sea_glow(rgba, WIDE, colour);
            if (is != glow[i].is) { printf("glow %u: %s\n", i, is ? "found where there is none" : "not found"); wrong++; continue; }
            if (is && (fabs(colour[2] + log(1.0 - 0.92 * most / 765.0)) > 0.02 * colour[2] + 0.004
                       || fabs(colour[0] / colour[2] - 0.5) > 0.03 || fabs(colour[1] / colour[2] - 0.25) > 0.03)) {
                printf("glow %u: %.3f %.3f %.3f\n", i, colour[0], colour[1], colour[2]);
                wrong++;
            }
        }
    }
    printf("sea camera: %u views, %u solved, %u wrong; worst: up %.3f deg, height %.2f%%, "
           "focal %.2f%%, places %.2f%% of the distance\n", seen, solved, wrong, worst_up,
           worst_height * 100, worst_focal * 100, worst_place * 100);
    return wrong || solved != seen || seen < 100 ? 1 : 0;
}
