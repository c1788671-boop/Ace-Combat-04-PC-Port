/* Checks how the game's map is read (ps2_land.c), on a made-up one: its tiles, heights and pictures, what
   lies beyond its edge, whether it is still the same, which parts a camera can see, and whether the
   corners of the ground fit a camera and are put where they belong; and the shape of the whole map. */
#include "ps2_land.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { OBJECT = 0x1000000, BLOCKS = 0x1100000, HEIGHTS = 0x1101000, GROUPS = 0x1110000, TILES = 0x1111000,
       TABLE = 0x1120000, COLOURS = 0x1130000, PICTURES = 0x1140000 };
static u8 ram[32 << 20];
static int wrong;
#define CHECK(x, ...) do { if (!(x)) { if (wrong++ < 10) { printf(__VA_ARGS__); putchar('\n'); } } } while (0)
static u32 seed = 1;
static double rnd(void) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0; }
static void word(u32 at, u32 v) { memcpy(ram + at, &v, 4); }
static u32 fold(int t) { return t < 0 ? (u32)(t & 15) : t > 255 ? (u32)(t & 15) + 240 : (u32)t; }

static u32 high_at(int x, int z) {
    u32 a = fold(x), b = fold(z);
    return ram[HEIGHTS + ram[BLOCKS + a / 16 + b / 16 * 16] * 1024 + a % 16 * 2 + b % 16 * 64];
}
static u32 entry_at(int x, int z) {
    u32 a = fold(x), b = fold(z);
    u16 e;
    memcpy(&e, ram + TILES + ram[GROUPS + a / 16 + b / 16 * 16] * 512 + (a % 16 + b % 16 * 16) * 2, 2);
    return e;
}

/* A camera at `at` (metres) that looks to `yaw`, `pitch` up. */
static ps2_cloud_camera camera(double x, double y, double z, double yaw, double pitch, double roll) {
    ps2_cloud_camera c;
    memset(&c, 0, sizeof c);
    double side[3] = { cos(yaw), -sin(yaw), 0 }, under[3] = { sin(yaw) * sin(pitch), cos(yaw) * sin(pitch), -cos(pitch) };
    c.ok = 1;
    c.at[0] = x; c.at[1] = y; c.at[2] = z;
    c.ahead[0] = sin(yaw) * cos(pitch); c.ahead[1] = cos(yaw) * cos(pitch); c.ahead[2] = sin(pitch);
    for (int k = 0; k < 3; k++) {
        c.right[k] = cos(roll) * side[k] + sin(roll) * under[k];
        c.down[k] = cos(roll) * under[k] - sin(roll) * side[k];
    }
    c.fx = 376.7; c.fy = 586.0; c.cx = 256.5; c.cy = 224.5;
    return c;
}

/* where a corner of the map, in game units from the middle, is in the picture; 0 behind the camera */
static int project(const ps2_cloud_camera *c, double x, double z, double up, double *px, double *py, double *q) {
    double v[3] = { x / 4.92 - c->at[0], z / 4.92 - c->at[1], up / 4.92 - c->at[2] }, a = 0, b = 0, d = 0;
    for (int k = 0; k < 3; k++) { a += v[k] * c->right[k]; b += v[k] * c->down[k]; d += v[k] * c->ahead[k]; }
    if (d < 5) return 0;
    *px = c->cx + c->fx * a / d;
    *py = c->cy + c->fy * b / d;
    *q = 1 / (4.92 * d);
    return 1;
}

int main(void) {
    static ps2_land land;
    static u8 half[PS2_LAND_LAYERS * 64 * 4];
    float far = 60000;
    u64 sign;
    u32 want = 0, seen = 0;
    int cut = 0;
    CHECK(!ps2_land_sign(ram) && !ps2_land_read(ram, &land) && ps2_land_far(ram) == 0, "a map without a game");
    word(0x410694, 0x20000000 | OBJECT);
    word(OBJECT + 0x08, BLOCKS); word(OBJECT + 0x0C, HEIGHTS); word(OBJECT + 0x1C, GROUPS);
    word(OBJECT + 0x20, TILES); word(OBJECT + 0x2C, TABLE); word(OBJECT + 0x34, COLOURS);
    memcpy(ram + OBJECT + 0xA4, &far, 4);
    for (int i = 0; i < 256; i++) {
        ram[BLOCKS + i] = (u8)(rnd() * 5);              /* the first of them lies at the height of the sea */
        ram[GROUPS + i] = (u8)(rnd() * 5);              /* and the first of these is water */
        ram[COLOURS + 4 * i] = (u8)(i * 3); ram[COLOURS + 4 * i + 1] = (u8)(255 - i); ram[COLOURS + 4 * i + 2] = (u8)(i ^ 90);
        ram[COLOURS + 4 * i + 3] = i < 8 ? 64 : 128;    /* eight colours of water */
    }
    for (int b = 0; b < 5; b++) for (int i = 0; i < 1024; i++) ram[HEIGHTS + b * 1024 + i] = b ? (u8)(rnd() * 40) : 0;
    for (int i = 0; i < 1024; i++) {
        word(TABLE + 4 * i, 0x20000000 | (PICTURES + 256 * i));
        for (int k = 0; k < 256; k++) ram[PICTURES + 256 * i + k] = i < 16 ? (u8)(rnd() * 8) : (u8)(rnd() * 256);
    }
    for (int g = 0; g < 5; g++) for (int i = 0; i < 256; i++) {
        u16 e = (u16)((g ? (int)(rnd() * 900) : (int)(rnd() * 16)) | (int)(rnd() * 4) << 10);
        memcpy(ram + TILES + g * 512 + i * 2, &e, 2);
    }
    sign = ps2_land_sign(ram);
    CHECK(sign && sign == ps2_land_sign(ram), "the same map has two signs");
    ram[GROUPS + 77] ^= 1;
    CHECK(ps2_land_sign(ram) != sign, "another map has the same sign");
    ram[GROUPS + 77] ^= 1;
    CHECK(ps2_land_far(ram) == 60000, "the ground ends at %.0f", ps2_land_far(ram));
    CHECK(ps2_land_read(ram, &land), "the map cannot be read");

    for (int z = -64; z < 320; z++) for (int x = -64; x < 320; x++) {       /* how many have land on them */
        u32 id = entry_at(x, z) & 1023, any = high_at(x, z) | high_at(x + 1, z) | high_at(x, z + 1) | high_at(x + 1, z + 1), dry = 0;
        for (int k = 0; k < 256; k++) dry |= ram[PICTURES + 256 * id + k] > 7;
        want += any || dry;
    }
    CHECK(land.tiles == want && want > 1000, "%u tiles with land, not %u", land.tiles, want);
    for (u32 b = 0; b < PS2_LAND_BLOCKS; b++) for (u32 i = 0; i < land.block[b].count; i++) {
        const ps2_land_tile *t = &land.tile[land.block[b].first + i];
        u32 e = entry_at(t->x, t->z);
        CHECK((t->x + 64) / 16 == (int)(b % PS2_LAND_ROW) && (t->z + 64) / 16 == (int)(b / PS2_LAND_ROW), "a tile is in another block");
        CHECK(t->high[0] == high_at(t->x, t->z) && t->high[1] == high_at(t->x + 1, t->z) && t->high[2] == high_at(t->x, t->z + 1)
              && t->high[3] == high_at(t->x + 1, t->z + 1), "wrong heights at %d, %d", t->x, t->z);
        CHECK(t->turned == (e >> 10 & 3), "the picture at %d, %d is turned", t->x, t->z);
        for (int k = 0; k < 256; k += 17) {
            u32 c = ram[PICTURES + 256 * (e & 1023) + k], at = (c & ~0x18u) | (c & 8) << 1 | (c & 16) >> 1;
            const u8 *texel = land.texels + (t->layer * 256u + (u32)k) * 4;
            CHECK(!memcmp(texel, ram + COLOURS + 4 * at, 3) && texel[3] == (at < 8 ? 128 : 255), "another picture at %d, %d", t->x, t->z);
        }
    }
    ps2_land_halve(land.texels, 16, land.layers, half);
    for (u32 i = 0; i < land.layers * 64; i += 13) for (int c = 0; c < 4; c++) {
        const u8 *a = land.texels + 4 * (i / 64 * 256 + i / 8 % 8 * 32 + i % 8 * 2) + c;
        CHECK(half[4 * i + (u32)c] == (a[0] + a[4] + a[64] + a[68] + 2) / 4, "half the size is not the mean of four");
    }

    for (int turn = 0; turn < 60; turn++) {         /* a block that is seen may not be left out */
        ps2_cloud_camera cam = camera(40000 * (rnd() - 0.5), 40000 * (rnd() - 0.5), 50 + 4000 * rnd(), 6.28 * rnd(), rnd() - 0.8, rnd() - 0.5);
        static u8 listed[PS2_LAND_BLOCKS];
        u16 list[PS2_LAND_BLOCKS];
        u32 n = ps2_land_view(&land, &cam, 513, 449, 9000, list);
        memset(listed, 0, sizeof listed);
        for (u32 i = 0; i < n; i++) listed[list[i]] = 1;
        for (u32 b = 0; b < PS2_LAND_BLOCKS; b++) for (u32 i = 0; i < land.block[b].count; i += 5) {
            const ps2_land_tile *t = &land.tile[land.block[b].first + i];
            double x, y, q;
            if (!project(&cam, (t->x - 128) * 2048.0, (t->z - 128) * 2048.0, t->high[0] * 80.0, &x, &y, &q)) continue;
            if (x < 0 || y < 0 || x > 512 || y > 448 || q > 1 / (4.92 * 9000)) continue;
            CHECK(listed[b], "a block in view is left out");
            seen++;
        }
        CHECK(n < PS2_LAND_BLOCKS, "all blocks are in view");
    }
    CHECK(seen > 1000, "only %u tiles in view", seen);

    for (int turn = 0; turn < 20000; turn++) {      /* one place: on the triangle that the game draws there, in the picture of its tile */
        static const int cuts[2][2][3] = { { { 0, 1, 3 }, { 0, 3, 2 } }, { { 0, 1, 2 }, { 1, 3, 2 } } };
        double x = (turn < 19000 ? 256 : 384) * (2 * rnd() - 1) + 256, z = 256 * 2 * rnd(), best = -1, up = 0, away = 0;       /* in halves of a tile */
        int ax = (int)floor(x), az = (int)floor(z), tx = (int)floor(x / 2), tz = (int)floor(z / 2), high[4];
        u32 e = entry_at(tx, tz), col, row, c;
        ps2_land_spot s, east, north;
        for (int k = 0; k < 4; k++) {
            int cx = ax + (k & 1), cz = az + (k >> 1);
            u32 a = fold((int)floor(cx / 2.0)), b = fold((int)floor(cz / 2.0));
            high[k] = ram[HEIGHTS + ram[BLOCKS + a / 16 + b / 16 * 16] * 1024 + a % 16 * 2 + (cx & 1) + (b % 16 * 2 + (cz & 1)) * 32];
        }
        for (int k = 0; k < 2; k++) {           /* the one that it lies in */
            const int *n = cuts[(ax + az) & 1][k];
            double q[3][2], area, w[3], least;
            for (int m = 0; m < 3; m++) { q[m][0] = ax + (n[m] & 1); q[m][1] = az + (n[m] >> 1); }
            area = (q[1][0] - q[0][0]) * (q[2][1] - q[0][1]) - (q[2][0] - q[0][0]) * (q[1][1] - q[0][1]);
            for (int m = 0; m < 3; m++) {
                const double *f = q[(m + 1) % 3], *g = q[(m + 2) % 3];
                w[m] = ((f[0] - x) * (g[1] - z) - (g[0] - x) * (f[1] - z)) / area;
            }
            least = fmin(w[0], fmin(w[1], w[2]));
            if (least > best) { best = least; up = w[0] * high[n[0]] + w[1] * high[n[1]] + w[2] * high[n[2]]; }
        }
        x = (x - 256) * 1024 / 4.92;
        z = (z - 256) * 1024 / 4.92;
        CHECK(best > -1e-9 && ps2_land_at(ram, x, z, &s), "nothing lies at %.0f, %.0f", x, z);
        CHECK(fabs(s.high - up * 80 / 4.92) < 0.01, "at %.0f, %.0f it is %.2f high, not %.2f", x, z, s.high, up * 80 / 4.92);
        if (best > 0.01) {                      /* and it faces across that triangle */
            ps2_land_at(ram, x + 0.5, z, &east);
            ps2_land_at(ram, x, z + 0.5, &north);
            away = fabs((east.high - s.high) * 2 + s.way[0] / s.way[2]) + fabs((north.high - s.high) * 2 + s.way[1] / s.way[2]);
        }
        CHECK(away < 0.01 && fabs(s.way[0] * s.way[0] + s.way[1] * s.way[1] + s.way[2] * s.way[2] - 1) < 1e-5 && s.way[2] > 0, "at %.0f, %.0f it faces another way", x, z);
        col = (u32)((x * 4.92 / 2048 + 128 - tx) * 16);
        row = (u32)((z * 4.92 / 2048 + 128 - tz) * 16);
        if (e & 1024) col = 15 - col;
        if (e & 2048) row = 15 - row;
        c = ram[PICTURES + 256 * (e & 1023) + col + row * 16];
        CHECK(s.water == (c < 8), "there is %s at %.0f, %.0f", s.water ? "water" : "land", x, z);
        {   double mean[3] = { 0, 0, 0 }, n = 0;
            for (int b = (int)row - 1; b <= (int)row + 1; b++) for (int a = (int)col - 1; a <= (int)col + 1; a++) if (a >= 0 && b >= 0 && a < 16 && b < 16) {
                u32 t = ram[PICTURES + 256 * (e & 1023) + a + b * 16], at = (t & ~0x18u) | (t & 8) << 1 | (t & 16) >> 1;
                if (at < 8 && c >= 8) continue;         /* a shore is not blue */
                for (int k = 0; k < 3; k++) mean[k] += ram[COLOURS + 4 * at + (u32)k];
                n++;
            }
            for (int k = 0; k < 3; k++) CHECK(fabs(mean[k] / n / 255 - s.colour[k]) < 1e-4, "it has another colour at %.0f, %.0f", x, z);
        }
    }
    {   ps2_land_spot s;
        CHECK(!ps2_land_at(NULL, 0, 0, &s) && !ps2_land_at(ram, 1e30, 0, &s) && !ps2_land_at(ram, 0, NAN, &s), "there is ground without a map");
    }

    for (int turn = 0; turn < 60; turn++) {         /* the corners of the game's ground, cut off as it does it */
        double yaw = 6.28 * rnd(), pitch = -0.1 - 0.6 * rnd(), roll = rnd() - 0.5, x = 9000 * rnd(), y = 9000 * rnd(), h = 300 + 2000 * rnd();
        ps2_cloud_camera cam = camera(x, y, h, yaw, pitch, roll), other = camera(x, y, h, yaw + 0.01, pitch, roll + 0.01);
        static ps2_sea_point p[4000], few[100];
        static double exact[4000][2];
        u32 n = 0, off = 0, fits, looked;
        for (int b = -30; b < 30; b++) for (int a = -30; a < 30 && n < 4000; a++) {
            double px, py, q, up = 80.0 * (int)(20 * rnd());
            if (!project(&cam, 2048.0 * (a + floor(x * 4.92 / 2048)), 2048.0 * (b + floor(y * 4.92 / 2048)), up, &px, &py, &q)) continue;
            if (px < 0 || py < 0 || px > 512 || py > 448) continue;
            exact[n][0] = px; exact[n][1] = py;
            p[n++] = (ps2_sea_point){ (float)(floor(px * 16) / 16), (float)(floor(py * 16) / 16), 0, 0, (float)q };
        }
        if (n < 40) continue;
        fits = ps2_land_fits(&cam, p, n);
        looked = (n + n / 512) / (n / 512 + 1);
        CHECK(fits > looked * 9 / 10 && fits <= looked, "the right camera has only %u of %u corners", fits, looked);
        CHECK(ps2_land_fits(&other, p, n) < 3, "another camera has %u of %u corners", ps2_land_fits(&other, p, n), looked);
        for (u32 i = 0; i < 100; i++) {         /* low over hills: nearly all of them cut off */
            u32 k = (u32)(rnd() * n);
            few[i] = p[k];
            if (i >= 8) { few[i].x += (float)(1 + 30 * rnd()); few[i].y += (float)(1 + 30 * rnd()); }
        }
        CHECK(ps2_land_fits(&cam, few, 100) > 5 && ps2_land_fits(&other, few, 100) < 3, "eight corners do not find the camera");
        for (u32 i = 0; i < n; i++) {
            float px = p[i].x, py = p[i].y;
            if (!ps2_land_settle(&cam, &px, &py, p[i].q)) { off++; continue; }
            CHECK(fabs(px - exact[i][0]) < 0.002 && fabs(py - exact[i][1]) < 0.002, "a corner is put %.3f, %.3f pixels off", px - exact[i][0], py - exact[i][1]);
        }
        CHECK(off < n / 50 + 2, "%u of %u corners are left as they are", off, n);
        {   float px = p[0].x + 3, py = p[0].y;
            CHECK(!ps2_land_settle(&cam, &px, &py, p[0].q * 1.01f) || fabsf(px - p[0].x - 3) < 0.1f, "something else is moved to the map");
        }
    }
    for (int turn = 0; turn < 60; turn++) {         /* low above the ground, looking down on it: every tile is cut off */
        const double yaw = 6.28 * rnd(), pitch = -1.57 + 0.5 * rnd(), roll = rnd() - 0.5, x = 9000 * rnd(), y = 9000 * rnd();
        const ps2_cloud_camera base = camera(x, y, 0, yaw, pitch, roll);
        ps2_sea_point p[40];
        ps2_cloud_camera cam, on, turned;
        ps2_land_spot s;
        u32 n = 0, lie, step, off;
        ps2_land_at(ram, x, y, &s);
        cam = camera(x, y, s.high + 40 + 80 * rnd(), yaw, pitch, roll);
        while (n < 40) {                            /* where a ray through the picture meets it */
            const double a = (512 * rnd() - cam.cx) / cam.fx, b = (448 * rnd() - cam.cy) / cam.fy;
            double near = 0, far = 0, d[3];
            for (int k = 0; k < 3; k++) d[k] = base.right[k] * a + base.down[k] * b + base.ahead[k];
            while (far < 3000 && ps2_land_at(ram, cam.at[0] + d[0] * far, cam.at[1] + d[1] * far, &s) && cam.at[2] + d[2] * far > s.high) { near = far; far += 5; }
            if (far >= 3000) { n = 0; break; }
            for (int k = 0; k < 40; k++) {
                const double half = 0.5 * (near + far);
                ps2_land_at(ram, cam.at[0] + d[0] * half, cam.at[1] + d[1] * half, &s);
                if (cam.at[2] + d[2] * half > s.high) near = half; else far = half;
            }
            p[n++] = (ps2_sea_point){ (float)(floor((a * cam.fx + cam.cx) * 16) / 16), (float)(floor((b * cam.fy + cam.cy) * 16) / 16), 0, 0, (float)(1 / (far * 4.92)) };
        }
        if (!n) continue;
        on = camera(cam.at[0] + 2 * cam.ahead[0], cam.at[1] + 2 * cam.ahead[1], cam.at[2] + 2 * cam.ahead[2], yaw, pitch, roll);
        turned = camera(cam.at[0], cam.at[1], cam.at[2], yaw, pitch + 0.03, roll + 0.03);
        CHECK(ps2_land_fits(&cam, p, n) < 3, "%u corners of tiles that are cut off are on the map", ps2_land_fits(&cam, p, n));
        lie = ps2_land_lies(ram, &cam, p, n);
        step = ps2_land_lies(ram, &on, p, n);
        off = ps2_land_lies(ram, &turned, p, n);
        CHECK(lie > n * 3 / 4, "turn %d: with the right camera %u of %u lie on the ground", turn, lie, n);     /* a sixteenth of a pixel is much on the steepest slopes */
        CHECK(step < n / 4 && off < n / 4, "turn %d: a step further %u of %u do, turned %u", turn, step, n, off);
        cut++;
    }
    CHECK(cut > 30, "only %d views of the ground from close above it", cut);
    CHECK(!ps2_land_lies(NULL, &(ps2_cloud_camera){ .ok = 1, .fx = 1, .fy = 1 }, &(ps2_sea_point){ .q = 1 }, 1), "something lies on the ground without a map");
    {   /* the whole map at once is the same as place by place; each quarter of a picture gets a colour of its own for that */
        static float high[PS2_LAND_PLACES * PS2_LAND_PLACES], bright[PS2_LAND_PLACES * PS2_LAND_PLACES];
        const double apart = 1024 / 4.92, half = PS2_LAND_PLACES / 2;
        ps2_land_spot s, mid;
        u32 wet = 0;
        for (int i = 0; i < 1024; i++) for (int k = 0; k < 256; k++) ram[PICTURES + 256 * i + k] = (u8)((i * 29 + (k % 16 / 8 + k / 128 * 2) * 61) % 256);
        CHECK(!ps2_land_shape(NULL, high, bright), "a shape without a map");
        CHECK(ps2_land_shape(ram, high, bright), "the map has no shape");
        for (int z = 0; z < PS2_LAND_PLACES; z += 3) for (int x = 0; x < PS2_LAND_PLACES; x += 3) {
            const int i = z * PS2_LAND_PLACES + x;
            ps2_land_at(ram, (x - half) * apart, (z - half) * apart, &s);
            ps2_land_at(ram, (x - half + 0.5) * apart, (z - half + 0.5) * apart, &mid);
            wet += mid.water != 0;
            CHECK(fabsf(high[i] - s.high) < 0.01f, "place %d, %d is %.1f m high, not %.1f", x, z, high[i], s.high);
            CHECK(mid.water ? bright[i] < 0 : fabsf(bright[i] - (0.2126f * mid.colour[0] + 0.7152f * mid.colour[1] + 0.0722f * mid.colour[2])) < 0.002f,
                  "place %d, %d is %.3f bright", x, z, bright[i]);
        }
        CHECK(wet > 100, "only %u places in water", wet);
    }
    free(land.tile);
    free(land.texels);
    if (wrong) { printf("%d things wrong\n", wrong); return 1; }
    printf("land: %u tiles with %u pictures read; nothing in view is left out\n", want, land.layers);
    return 0;
}
