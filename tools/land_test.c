/* Checks how the game's map is read (ps2_land.c), on a made-up one: its tiles, heights and pictures, what
   lies beyond its edge, whether it is still the same, which parts a camera can see, and whether the
   corners of the ground fit a camera and are put where they belong. */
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
    free(land.tile);
    free(land.texels);
    if (wrong) { printf("%d things wrong\n", wrong); return 1; }
    printf("land: %u tiles with %u pictures read; nothing in view is left out\n", want, land.layers);
    return 0;
}
