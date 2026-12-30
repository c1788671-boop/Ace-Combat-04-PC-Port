/* Checks where the afterburners are (ps2_flame.c): the game's records of two engines on aircraft in any attitude, seen by any
   camera, near and far; which of the sprites, cut off to 1/16 of a pixel as the game does it, belong to them; the end of the
   nozzle from the corners of an aircraft, flat nozzles from its triangles, and the part of the picture a flame is seen in. */
#include "ps2_flame.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int wrong;
#define CHECK(x, ...) do { if (!(x)) { if (wrong++ < 10) { printf(__VA_ARGS__); putchar('\n'); } } } while (0)
static const double FX = 376.7, FY = 586.0, CX = 256.5, CY = 224.5;

static u32 seed = 1;
static double rnd(void) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0; }

/* a place as it is after the game has put it into the picture */
static void seen(const double *p, float *at) {
    double x = floor((CX + FX * p[0] / p[2]) * 16) / 16, y = floor((CY + FY * p[1] / p[2]) * 16) / 16;
    at[0] = (float)((x - CX) / FX * p[2]);
    at[1] = (float)((y - CY) / FY * p[2]);
    at[2] = (float)p[2];
}

/* triangles of an aircraft around one engine: across, up and backwards from its disc */
static float skin[4096][3];
static u32 skins;
static double disc_at[3], back[3], across[3], above[3];

static void corner_at(double x, double y, double t) {
    double p[3];
    for (int k = 0; k < 3; k++) p[k] = disc_at[k] + x * across[k] + y * above[k] + t * back[k];
    seen(p, skin[skins++]);
}

static void sheet(double x0, double y0, double x1, double y1, double t0, double t1, double x2, double y2, double x3, double y3, double t2, double t3) {
    corner_at(x0, y0, t0); corner_at(x1, y1, t1); corner_at(x2, y2, t2);
    corner_at(x2, y2, t2); corner_at(x1, y1, t1); corner_at(x3, y3, t3);
}

/* a flat nozzle: its flaps reach `tip` less far back at the sides; inside, outside and the wall it begins at */
static void flat_nozzle(double w, double h, double end, double tip) {
    for (int s = -1; s < 2; s += 2) {
        for (int i = -2; i < 2; i++) {
            double a = 0.5 * i, b = a + 0.5, ea = end - tip * fabs(a), eb = end - tip * fabs(b);
            sheet(a * w, s * h, b * w, s * h, -1, -1, a * w, s * h, b * w, s * h, ea, eb);
            sheet(a * w, s * (h + 1.6), b * w, s * (h + 1.6), -6, -6, a * w, s * h, b * w, s * h, ea, eb);
        }
        sheet(s * w, -h, s * w, h, -1, -1, s * w, -h, s * w, h, end - tip, end - tip);
        sheet(s * (w + 0.5), -h - 1, s * (w + 0.5), h + 1, -8, -8, s * (w + 0.5), -h, s * (w + 0.5), h, end - tip, end - tip);
    }
    sheet(-w, -h, w, -h, -0.2, -0.2, -w, h, w, h, -0.2, -0.2);
}

static void round_nozzle(double r, double end) {
    for (int i = 0; i < 12; i++) {
        double a = i * 0.5235988, b = a + 0.5235988, c = r * cos(a), s = r * sin(a), d = r * cos(b), e = r * sin(b);
        sheet(c, s, d, e, -1, -1, c, s, d, e, end, end);
        sheet(1.3 * c, 1.3 * s, 1.3 * d, 1.3 * e, -3, -3, c, s, d, e, end, end);
    }
}

static void tail_beside(void) {
    for (int i = 0; i < 90; i++) {
        double x = -3.6 - 3 * rnd(), y = -2 + 6 * rnd(), t = -8 + 12 * rnd();
        corner_at(x, y, t); corner_at(x - 2 * rnd(), y + 2 * rnd(), t + rnd()); corner_at(x - rnd(), y, t + 2 * rnd());
    }
}

/* ---- the game's memory ---- */
#define UNITS 4.92
#define RECORDS (0x500000u + 0x22C30u)
#define KINDS 0x480000u
static u8 *ram;
static void put(u32 at, u32 v) { memcpy(ram + at, &v, 4); }
static void putf(u32 at, double v) { float f = (float)v; memcpy(ram + at, &f, 4); }

static void kind(u32 type, u32 alpha, double length, u32 how, double half) {
    const u32 at = KINDS + 48u * type;
    put(at, alpha << 24 | 0x735A46u);
    putf(at + 0x0C, length);
    put(at + 0x10, how);
    putf(at + 0x14, half);
}

/* where: east, north and up in metres; turn: pitch, yaw, roll */
static void record(u32 i, const double *where, const double *turn, u32 type, double open, u32 strong) {
    const u32 at = RECORDS + 64u * i;
    putf(at, where[0] * UNITS); putf(at + 4, -where[2] * UNITS); putf(at + 8, where[1] * UNITS); putf(at + 12, 1);
    for (u32 k = 0; k < 3; k++) putf(at + 16 + 4 * k, turn[k]);
    putf(at + 0x24, open);
    for (u32 k = 0; k < 4; k++) put(at + 0x28 + 4 * k, strong);
    ram[at + 0x38] = (u8)type;
}

/* v turned around a, which is 1 long */
static void around(const double *a, double by, double *v) {
    double c[3] = { a[1] * v[2] - a[2] * v[1], a[2] * v[0] - a[0] * v[2], a[0] * v[1] - a[1] * v[0] }, d = a[0] * v[0] + a[1] * v[1] + a[2] * v[2];
    for (int k = 0; k < 3; k++) v[k] = v[k] * cos(by) + c[k] * sin(by) + a[k] * d * (1 - cos(by));
}

/* The axes of something that looks north, after it has turned to the right, raised its nose and leaned to the right: right, up, nose. */
static void attitude(const double *turn, double axis[3][3]) {
    static const double start[3][3] = { { 1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 } };
    memcpy(axis, start, sizeof start);
    for (int step = 0; step < 3; step++) {
        double about[3];
        memcpy(about, axis[step == 0 ? 1 : step == 1 ? 0 : 2], sizeof about);
        for (int i = 0; i < 3; i++) around(about, step == 0 ? -turn[1] : step == 1 ? turn[0] : turn[2], axis[i]);
    }
}

static double dot(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

int main(void) {
    u32 looks = 0, flats = 0;
    ram = calloc(1, 0x600000);
    put(0x4106B4u, 0x500000u);
    put(0x2B8530u, KINDS);
    kind(3, 0x90, 7.1, 0, 2.2);
    kind(10, 0x60, 7.1, 0, 2.2);
    kind(12, 0, 4, 2, 0.01);            /* no afterburner */
    for (int turn = 0; turn < 400; turn++) {
        const u32 slot[2] = { (u32)turn % 4u, 4u + (u32)turn % 3u }, type = turn % 5 ? 3u : 10u, strong = type == 3u ? 127u : 40u;
        const double look[3] = { 2 * rnd() - 1, 6.2831853 * rnd(), 2 * rnd() - 1 }, far = 40.0 * pow(60.0, rnd()), open = 0.2 + 0.8 * rnd();
        double body[3] = { 3 * rnd() - 1.5, 6.2831853 * rnd(), 6 * rnd() - 3 }, eye[3][3], axis[3][3], nose[3], way[3], side[3], up[3], disc[2][3], where[2][3];
        ps2_cloud_camera cam = { .ok = 1, .fx = FX, .fy = FY, .cx = CX, .cy = CY };
        ps2_flame_world world, then, half;
        ps2_flame f[2];
        attitude(look, eye);
        attitude(body, axis);
        for (int k = 0; k < 3; k++) {
            cam.right[k] = eye[0][k];
            cam.down[k] = -eye[1][k];
            cam.ahead[k] = eye[2][k];
            cam.at[k] = (rnd() - 0.5) * (k == 2 ? 6000 : 30000);
        }
        nose[0] = (rnd() - 0.5) * far; nose[1] = (rnd() - 0.5) * far * 0.6; nose[2] = far + 30;     /* between both discs, from the camera */
        for (int k = 0; k < 3; k++) {
            const double *seen_on = k == 0 ? cam.right : k == 1 ? cam.down : cam.ahead;
            way[k] = -dot(axis[2], seen_on);
            side[k] = dot(axis[0], seen_on);
            up[k] = dot(axis[1], seen_on);
        }
        memset(ram + RECORDS, 0, 516);
        for (int e = 0; e < 2; e++) {
            for (int k = 0; k < 3; k++) disc[e][k] = nose[k] + (e ? 3.1 : -3.1) * side[k];
            for (int k = 0; k < 3; k++) where[e][k] = cam.at[k] + (disc[e][0] * cam.right[k] + disc[e][1] * cam.down[k] + disc[e][2] * cam.ahead[k]) / UNITS;
            record(slot[e], where[e], body, type, open, strong);
        }
        record(7, where[0], body, 12, 1, 127);
        put(RECORDS + 512, 1u << slot[0] | 1u << slot[1] | 1u << 7);
        ps2_flame_read(ram, &world);
        for (u32 i = 0; i < PS2_FLAME_MOST; i++) CHECK((world.engine[i].puffs != 0) == (i == slot[0] || i == slot[1]), "%d: engine %u has %u sprites", turn, i, world.engine[i].puffs);
        for (int e = 0; e < 2; e++) {
            const ps2_flame_engine *it = &world.engine[slot[e]];
            double off = 0, along = 0, across = 0;
            CHECK(ps2_flame_seen(it, &cam, &f[e]), "%d: no flame", turn);
            for (int k = 0; k < 3; k++) {
                off = fmax(off, fabs(f[e].at[k] - disc[e][k]));
                along += f[e].along[k] * way[k];
                across += f[e].side[k] * side[k];
            }
            CHECK(off < 0.03 && along > 0.999999 && across > 0.999999, "%d: a flame %.3f units off, pointing %.2f degrees off, its side %.2f", turn, off,
                  acos(fmin(along, 1)) * 57.3, acos(fmin(across, 1)) * 57.3);
            CHECK(it->puffs == 7 && it->type == type && fabs(it->step - 2.3667) < 0.001 && fabs(f[e].radius - 1.06 * 2.2) < 0.001 && fabs(f[e].lip - 1.29 * 2.3667) < 0.001,
                  "%d: %u sprites %.3f apart, %.3f and %.3f", turn, it->puffs, it->step, f[e].radius, f[e].lip);
            CHECK(fabs(f[e].glow - open * open) < 0.001 && fabs(f[e].strength - (type == 3u ? 1.0 : 0.326)) < 0.002, "%d: glows %.3f, strength %.3f", turn, f[e].glow, f[e].strength);
        }
        if (nose[2] + 17 * way[2] < 12) continue;
        looks++;
        for (int e = 0; e < 2; e++) for (int s = 0; s < 8; s++) {        /* its own sprites, whichever engine is asked */
            double q[3];
            float at[3];
            for (int k = 0; k < 3; k++) q[k] = disc[e][k] + 7.1 / 3 * s * way[k];
            seen(q, at);
            for (int o = 0; o < 2; o++) for (int as = 0; as < 2; as++) {
                const int is = ps2_flame_sprite(&world.engine[slot[o]], &f[o], at, as, 1 / (16 * FX));
                CHECK(o == e && as == (s == 0) ? is == s : is < 0, "%d: sprite %d of engine %d is number %d of engine %d as a %s", turn, s, e, is, o, as ? "disc" : "puff");
            }
        }
        for (int s = 0; s < 6; s++) {      /* smoke elsewhere */
            double q[3] = { nose[0] + 60 * (rnd() - 0.5) + 80, nose[1] + 60 * (rnd() - 0.5), nose[2] + 40 * rnd() + 5 };
            float at[3];
            seen(q, at);
            CHECK(ps2_flame_sprite(&world.engine[slot[0]], &f[0], at, s & 1, 1 / (16 * FX)) < 0, "%d: smoke is taken for part of a flame", turn);
        }
        then = world;                       /* between two steps */
        for (int k = 0; k < 3; k++) where[0][k] += 10 * axis[2][k];
        body[1] += 0.1;
        record(slot[0], where[0], body, type, open, strong);
        ps2_flame_read(ram, &world);
        ps2_flame_between(&then, &world, 0.5, &half);
        CHECK(fabs(dot(half.engine[slot[0]].back, half.engine[slot[0]].back) - 1) < 1e-6 && fabs(half.engine[slot[0]].at[0] - 0.5 * (then.engine[slot[0]].at[0] + world.engine[slot[0]].at[0])) < 1e-6
              && dot(half.engine[slot[0]].back, then.engine[slot[0]].back) > 0.998 && dot(half.engine[slot[0]].back, world.engine[slot[0]].back) > 0.998, "%d: not between both", turn);

        {   /* the nozzle: rings of corners, the last of them its end, and other parts of the aircraft */
            static float corner[600][3];
            const double end = 2.5 + 4 * rnd(), wide = 2.0 + 0.8 * rnd();
            ps2_flame g = f[0];
            u32 m = 0;
            for (int r = 0; r < 3; r++) for (int a = 0; a < 24; a++, m++) {
                double t = r == 0 ? -0.2 : r == 1 ? 0.45 * end : end, big = r == 1 ? wide * 1.1 : wide, q[3], w = a * 15 / 57.29578;
                for (int k = 0; k < 3; k++) q[k] = nose[k] - 3.1 * side[k] + t * way[k] + big * (cos(w) * side[k] + sin(w) * up[k]);
                seen(q, corner[m]);
            }
            for (; m < 400; m++) {              /* a tail beside it */
                double q[3], a = 3 + 3 * rnd(), b = -6 + 14 * rnd(), c = rnd();
                for (int k = 0; k < 3; k++) q[k] = nose[k] - 3.1 * side[k] + b * way[k] - a * side[k] + c * up[k];
                seen(q, corner[m]);
            }
            if (nose[2] > 1500 || nose[2] - 12 < 8) continue;
            CHECK(ps2_flame_nozzle(&g, (const float (*)[3])corner, m, 1 / (16 * FX)), "%d: no nozzle, %.0f units away", turn, nose[2]);
            CHECK(fabs(g.lip - end) < 0.15 + nose[2] / 6000 && fabs(g.radius - wide) < 0.1 + nose[2] / 6000,
                  "%d: the nozzle ends %.2f behind the disc and is %.2f wide, not %.2f and %.2f", turn, g.lip, g.radius, end, wide);
            g = f[0];
            CHECK(!ps2_flame_nozzle(&g, (const float (*)[3])corner + 72, m - 72, 1 / (16 * FX)) && g.lip == f[0].lip, "%d: a nozzle without a ring", turn);
        }
        if (nose[2] < 700) {        /* a flat one, however it is turned around its axis; and a round one is not taken for flat */
            const double turned = 6.2831853 * rnd(), h = (0.38 + 0.2 * rnd()), w = 2.1 + 0.8 * rnd(), tip = turn & 1 ? 0.0 : 2.4 * rnd(),
                         end = 2.8 + 0.85 * tip + 3 * rnd(), loose = nose[2] / (16 * FX);
            ps2_flame g = f[0];
            float box[4];
            double turn_off;
            for (int k = 0; k < 3; k++) {
                disc_at[k] = nose[k] - 3.1 * side[k];
                back[k] = way[k];
                across[k] = cos(turned) * side[k] + sin(turned) * up[k];
                above[k] = cos(turned) * up[k] - sin(turned) * side[k];
            }
            g.radius *= (float)(0.68 + 0.32 * rnd());       /* the disc is smaller from the side */
            skins = 0;
            tail_beside();
            flat_nozzle(w, h * w, end, tip);
            CHECK(ps2_flame_flat(&g, (const float (*)[3])skin, skins), "%d: a flat nozzle %.0f units away is not found", turn, nose[2]);
            turn_off = fabs(g.side[0] * across[0] + g.side[1] * across[1] + g.side[2] * across[2]);
            CHECK(fabs(g.radius - w) < 0.02 + 0.5 * loose && fabs(g.high - h * w) < 0.02 + 0.6 * loose && fabs(g.lip - end) < 0.2 + loose
                  && fabs(g.tip - tip) < 0.2 + 2 * loose && acos(fmin(turn_off, 1.0)) < 0.02 + loose,
                  "%d: %.0f units away a flat nozzle is %.2f x %.2f, ends at %.2f, %.2f less at the sides, turned %.1f degrees off, not %.2f x %.2f, %.2f, %.2f",
                  turn, nose[2], g.radius, g.high, g.lip, g.tip, acos(fmin(turn_off, 1.0)) * 57.3, w, h * w, end, tip);
            flats++;
            if (nose[2] + 40 * way[2] > 12 && ps2_flame_box(&g, FX, FY, CX, CY, 512, 448, box))
                for (int s = 0; s <= 20; s++) for (int a = 0; a < 8; a++) {
                    double p[3], t = g.lip - g.tip + s / 20.0 * (FLAME_END_FLAT * g.radius + g.tip), x, y;
                    for (int k = 0; k < 3; k++) p[k] = g.at[k] + t * g.along[k] + (a & 1 ? 1 : -1) * g.radius * (a & 2 ? 1.0 : 0.5) * g.side[k] + (a & 4 ? 1 : -1) * g.high * above[k];
                    x = CX + FX * p[0] / p[2];
                    y = CY + FY * p[1] / p[2];
                    if (x < 0 || y < 0 || x > 512 || y > 448) continue;
                    CHECK(x >= box[0] && x <= box[2] && y >= box[1] && y <= box[3], "%d: part of the flat flame is outside of its box", turn);
                }
            g = f[0];
            skins = 0;
            round_nozzle(w, end);
            tail_beside();
            CHECK(!ps2_flame_flat(&g, (const float (*)[3])skin, skins) && g.high == 0 && g.lip == f[0].lip, "%d: a round nozzle is taken for a flat one", turn);
            skins = 0;
            tail_beside();
            CHECK(!ps2_flame_flat(&g, (const float (*)[3])skin, skins), "%d: a flat nozzle where there is none", turn);
            skins = 0;
            flat_nozzle(w, 0.9 * w, end, tip);
            CHECK(!ps2_flame_flat(&g, (const float (*)[3])skin, skins), "%d: a square nozzle is taken for a flat one", turn);
            skins = 0;
            flat_nozzle(3 * w, 0.5 * w, end, tip);
            CHECK(!ps2_flame_flat(&g, (const float (*)[3])skin, skins), "%d: a gap much wider than the disc is taken for a nozzle", turn);
        }
        {   /* where it is seen */
            float box[4];
            if (nose[2] + 30 * way[2] < 12) continue;
            if (!ps2_flame_box(&f[0], FX, FY, CX, CY, 512, 448, box)) box[0] = box[1] = 1e9f, box[2] = box[3] = -1e9f;
            for (int s = 0; s <= 20; s++) for (int a = 0; a < 16; a++) {
                double p[3], w = a / 16.0 * 6.2831853, t = f[0].lip + s / 20.0 * FLAME_END * f[0].radius, x, y;
                for (int k = 0; k < 3; k++) p[k] = f[0].at[k] + t * f[0].along[k] + 0.85 * f[0].radius * (cos(w) * side[k] + sin(w) * up[k]);
                x = CX + FX * p[0] / p[2];
                y = CY + FY * p[1] / p[2];
                if (x < 0 || y < 0 || x > 512 || y > 448) continue;
                CHECK(x >= box[0] && x <= box[2] && y >= box[1] && y <= box[3], "%d: part of the flame is outside of its box", turn);
            }
        }
    }
    {   /* one behind the camera, one that is nowhere, and none */
        ps2_flame f = { .at = { 0, 0, -100 }, .along = { 0, 0, -1 }, .radius = 2.3f, .lip = 3, .strength = 1, .glow = 1 };
        ps2_flame_world w;
        ps2_cloud_camera cam = { .ok = 1 };
        double at[3] = { 0, 0, NAN }, turn[3] = { 0 };
        float box[4];
        CHECK(!ps2_flame_box(&f, FX, FY, CX, CY, 512, 448, box), "a flame behind the camera is seen");
        record(0, at, turn, 3, 1, 127);
        put(RECORDS + 512, 1);
        ps2_flame_read(ram, &w);
        CHECK(!w.engine[0].puffs && !ps2_flame_seen(&w.engine[0], &cam, &f), "a flame that is nowhere");
        put(0x4106B4u, 0);
        ps2_flame_read(ram, &w);
        for (u32 i = 0; i < PS2_FLAME_MOST; i++) CHECK(!w.engine[i].puffs, "flames without a mission");
        ps2_flame_read(NULL, &w);
    }
    if (wrong || looks < 200 || flats < 100) { printf("%d things wrong, %u views, %u of flat nozzles\n", wrong, looks, flats); return 1; }
    printf("flames: %u views of two engines, near and far; %u of flat nozzles\n", looks, flats);
    return 0;
}
