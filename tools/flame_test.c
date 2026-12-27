/* Checks how the afterburners are found (ps2_flame.c): two engines whose sprites are mixed and cut off
   to 1/16 of a pixel as the game does it, near and far, other sprites around, the end of the nozzle
   from the corners of an aircraft, flat nozzles from its triangles, and the part of the picture a flame is seen in. */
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

static int nearer(const void *a, const void *b) {
    float x = ((const ps2_flame_sprite *)a)->at[2], y = ((const ps2_flame_sprite *)b)->at[2];
    return (x < y) - (x > y);
}

int main(void) {
    static const float full[7] = { 128, 93, 83, 65, 58, 32, 27 };
    u32 looks = 0, flats = 0;
    for (int turn = 0; turn < 400; turn++) {
        double way[3], side[3], up[3], nose[3], len, far = 40.0 * pow(60.0, rnd()), power = turn % 5 ? 1.0 : 0.3;
        ps2_flame_sprite disc[2], puff[24];
        ps2_flame f[PS2_FLAME_MOST];
        u32 from[PS2_FLAME_MOST], n = 0, found;
        u8 used[24];
        for (int k = 0; k < 3; k++) way[k] = rnd() - 0.5;
        len = sqrt(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
        if (len < 0.05) continue;
        for (int k = 0; k < 3; k++) way[k] /= len;
        side[0] = way[2]; side[1] = 0; side[2] = -way[0];
        len = hypot(side[0], side[2]);
        if (len < 0.2) continue;
        side[0] /= len; side[2] /= len;
        up[0] = way[1] * side[2] - way[2] * side[1]; up[1] = way[2] * side[0] - way[0] * side[2]; up[2] = way[0] * side[1] - way[1] * side[0];
        nose[0] = (rnd() - 0.5) * far; nose[1] = (rnd() - 0.5) * far * 0.6; nose[2] = far + 30;
        for (int e = 0; e < 2; e++) {
            double p[3];
            for (int k = 0; k < 3; k++) p[k] = nose[k] + (e ? 3.1 : -3.1) * side[k];
            seen(p, disc[e].at);
            disc[e].half = 2.18f;
            disc[e].alpha = 1.0f;
            for (int s = 0; s < 7; s++, n++) {
                double q[3];
                for (int k = 0; k < 3; k++) q[k] = p[k] + 2.367 * (s + 1) * way[k];
                if (q[2] < 5) q[2] = 5;
                seen(q, puff[n].at);
                puff[n].half = 4;
                puff[n].alpha = (float)(power * full[s] / 255 * (0.9 + 0.2 * rnd()));
            }
        }
        for (int s = 0; s < 6; s++, n++) {      /* smoke elsewhere */
            double q[3] = { nose[0] + 60 * (rnd() - 0.5) + 80, nose[1] + 60 * (rnd() - 0.5), nose[2] + 40 * rnd() + 5 };
            seen(q, puff[n].at);
            puff[n].half = 6;
            puff[n].alpha = 0.5f;
        }
        if (nose[2] + 17 * way[2] < 12) continue;
        qsort(puff, n, sizeof *puff, nearer);   /* the farthest first, whatever engine it belongs to */
        found = ps2_flame_find(disc, 2, puff, n, 1 / (16 * FX), f, used, from);
        CHECK(found == 2, "%d: %u flames", turn, found);
        looks++;
        for (u32 i = 0; i < found; i++) {
            double along = f[i].along[0] * way[0] + f[i].along[1] * way[1] + f[i].along[2] * way[2];
            double loose = f[i].at[2] / (16 * FX);
            CHECK(from[i] == i && acos(fmin(along, 1.0)) < 0.01 + loose / 10, "%d: %.0f units away the flame points %.1f degrees off", turn, f[i].at[2], acos(fmin(along, 1.0)) * 57.3);
            CHECK(fabs(f[i].lip - 1.29 * 2.367) < 0.05 + loose, "%d: nozzle ends at %.2f", turn, f[i].lip);
            CHECK(power < 1 ? fabs(f[i].strength - 0.415) < 0.08 : f[i].strength == 1.0f, "%d: strength %.2f of %.1f", turn, f[i].strength, power);
        }
        found = 0;
        for (u32 i = 0; i < n; i++) found += used[i];
        CHECK(found == 14, "%d: %u sprites belong to flames", turn, found);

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
    {   /* one behind the camera, and a disc without a flame */
        ps2_flame f = { .at = { 0, 0, -100 }, .along = { 0, 0, -1 }, .radius = 2.3f, .lip = 3, .strength = 1, .glow = 1 };
        ps2_flame_sprite disc = { { 0, 0, 100 }, 2, 1 }, far_ = { { 0, 0, 160 }, 4, 0.5f };
        float box[4];
        u32 from;
        u8 used;
        CHECK(!ps2_flame_box(&f, FX, FY, CX, CY, 512, 448, box), "a flame behind the camera is seen");
        CHECK(!ps2_flame_find(&disc, 1, &far_, 1, 1e-4, &f, &used, &from) && !used, "a disc with a sprite far behind it is a flame");
    }
    if (wrong || looks < 200 || flats < 100) { printf("%d things wrong, %u views, %u of flat nozzles\n", wrong, looks, flats); return 1; }
    printf("flames: %u views of two engines, near and far; %u of flat nozzles\n", looks, flats);
    return 0;
}
