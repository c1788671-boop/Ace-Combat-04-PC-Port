/* Checks the clouds with volume (ps2_cloud.c) on a made-up flight: the camera read from
   a matrix, the layer of clouds read from the game's memory and the map made from it,
   what of it is in the picture, a way through a cloud, the noise, and the sea as the
   game's camera sees it. */
#include "ps2_cloud.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define FIELD (2048 / 4.92)     /* metres, of the game's map of the clouds */
#define TOP (3000 + 3.2 * 770)  /* so high the towers of these clouds may reach */
static int wrong;
#define CHECK(x, ...) do { if (!(x)) { if (wrong++ < 10) { printf(__VA_ARGS__); putchar('\n'); } } } while (0)

static ps2_cloud_layer sky;
static u8 game[256 * 256], swell[PS2_CLOUD_MAP * PS2_CLOUD_MAP], more[PS2_CLOUD_MAP * PS2_CLOUD_MAP], map[PS2_CLOUD_MAP_BYTES];
static u8 noise[4 * PS2_CLOUD_NOISE * PS2_CLOUD_NOISE * PS2_CLOUD_NOISE];

/* A round cloud 5 fields wide to each side and 3000 m up, so many fields to the east and north. */
static void one_cloud(int east, int north) {
    for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) game[y * 256 + x] = hypot(x - 128 - east, 128 - y - north) <= 5 ? 255 : 0;
    ps2_cloud_map(game, swell, more, 0, 0, map);
    sky = (ps2_cloud_layer){ .any = 1, .middle = 3000, .high = 770, .low = 240, .wide = 3600 };
}

/* The matrix the game would hold for a camera at `at` (metres east, north, up). */
static void matrix(float *m, const double *at, double yaw, double pitch, double roll) {
    double ahead[3] = { sin(yaw) * cos(pitch), cos(yaw) * cos(pitch), sin(pitch) };
    double side[3] = { cos(yaw), -sin(yaw), 0 };
    double under[3] = { sin(yaw) * sin(pitch), cos(yaw) * sin(pitch), -cos(pitch) };
    double r[3], d[3];
    const double *axis[3] = { r, d, ahead };
    for (int i = 0; i < 3; i++) {
        r[i] = cos(roll) * side[i] + sin(roll) * under[i];
        d[i] = cos(roll) * under[i] - sin(roll) * side[i];
    }
    memset(m, 0, 16 * sizeof *m);
    for (int i = 0; i < 3; i++) {
        m[i] = (float)axis[i][0];
        m[4 + i] = (float)-axis[i][2];
        m[8 + i] = (float)axis[i][1];
        m[12 + i] = (float)(-4.92 * (axis[i][0] * at[0] + axis[i][1] * at[1] + axis[i][2] * at[2]));
    }
    m[15] = 1.0f;
}

int main(void) {
    static ps2_cloud_uniform u;
    ps2_cloud_camera cam;
    float m[16] = {0};
    double at[3] = { 300, -9000, 2000 };
    int seen = 0, hidden = 0;
    CHECK(!ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam), "zeros taken for a camera");
    m[0] = m[5] = m[10] = m[15] = 1;
    CHECK(!ps2_cloud_game_camera(m, 1, 1, 512, 448, &cam), "a menu's matrix taken for a camera");
    m[6] = NAN;
    CHECK(!ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam), "not a number taken for a camera");
    srand(4);
    ps2_cloud_noise(noise);
    ps2_cloud_more(more);
    ps2_cloud_swell(swell);
    one_cloud(0, 0);
    /* what of the layer is in the picture, and how near */
    for (int f = 0; f < 3600; f++) {
        double roll = 1.4 * sin(f / 170.0), yaw = 0.5 * sin(f / 400.0), pitch = 1.2 * sin(f / 230.0), near = 1e9, found;
        at[1] += 4;
        at[2] = 3700 + 3200 * sin(f / 300.0);
        matrix(m, at, yaw, pitch, roll);
        CHECK(ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam), "camera refused in frame %d", f);
        CHECK(fabs(cam.at[0] - at[0]) + fabs(cam.at[1] - at[1]) + fabs(cam.at[2] - at[2]) < 0.1, "camera in the wrong place");
        found = ps2_cloud_view(&sky, &cam, 512, 448, &u);
        CHECK(fabs(u.layer[0] - (3000 - at[2])) < 0.1 && u.layer[1] == 770 && u.layer[2] == 240 && u.down[3] == 0, "the layer is somewhere else");
        if (at[2] > 2760 && at[2] < TOP) { CHECK(found == 0, "frame %d: %.0f m to the clouds from among them", f, found); continue; }
        for (int y = 0; y <= 448; y += 64) for (int x = 0; x <= 512; x += 64) {
            double up = cam.ahead[2] + (x - cam.cx) / cam.fx * cam.right[2] + (y - cam.cy) / cam.fy * cam.down[2], far = ((at[2] < 3000 ? 2760 : TOP) - at[2]) / up;
            if (far > 0 && far < near) near = far;
        }
        if (near < 59000) { CHECK(found > 0 && fabs(found / near - 1) < 1e-3, "frame %d: the clouds begin %.0f m ahead, not %.0f", f, near, found); seen++; }
        else if (near > 61000) { CHECK(found < 0, "frame %d: clouds %.0f m ahead that are not in the picture", f, found); hidden++; }
    }
    CHECK(seen > 500 && hidden > 100, "clouds seen in %d pictures and not in %d", seen, hidden);
    {   /* where the camera is on the map: it moves on it as it flies, and the wind moves the map; both repeat */
        static const double go[5][3] = { { 1000, 0, 0 }, { 0, 1000, 0 }, { 0, 0, 300 }, { 256 * FIELD, -512 * FIELD, 0 }, { 0, 0, 0 } };
        ps2_cloud_uniform v;
        sky.moved[0] = 123456; sky.moved[1] = -65432; sky.age = 40;
        ps2_cloud_view(&sky, &cam, 512, 448, &u);
        for (int i = 0; i < 5; i++) for (int wind = 0; wind < 2; wind++) {
            const double x = go[i][0] / (256 * FIELD), y = go[i][1] / (256 * FIELD);
            ps2_cloud_camera c = cam;
            ps2_cloud_layer s = sky;
            for (int k = 0; k < 3; k++) *(wind && k < 2 ? &s.moved[k] : &c.at[k]) += go[i][k];
            if (i == 4) s.age += 100;
            ps2_cloud_view(&s, &c, 512, 448, &v);
            CHECK(fabs(remainder(v.map[0] - u.map[0] - x, 1)) < 1e-5 && fabs(remainder(v.map[1] - u.map[1] + y, 1)) < 1e-5, "way %d: at %.4f, %.4f on the map", i, v.map[0], v.map[1]);
            CHECK(fabs(remainder(v.from[0] - u.from[0] - go[i][0] / 3600, 10)) < 1e-4 && fabs(remainder(v.from[1] - u.from[1] - go[i][1] / 3600, 10)) < 1e-4
                  && fabs(remainder(v.from[2] - u.from[2] - 1.5 * go[i][2] / 3600 + (i == 4 ? 0.15 : 0), 10)) < 1e-4, "way %d: at %.3f, %.3f, %.3f among the billows", i, v.from[0], v.from[1], v.from[2]);
            for (int k = 0; k < 3; k++) CHECK(v.from[k] >= 0 && v.from[k] <= 10 && v.map[k] >= 0 && v.map[k] <= 1, "way %d: beyond what repeats", i);
        }
        cam.ok = 0;
        CHECK(ps2_cloud_view(&sky, &cam, 512, 448, &u) < 0, "clouds without a camera");
        cam.ok = 1; sky.any = 0;
        CHECK(ps2_cloud_view(&sky, &cam, 512, 448, &u) < 0, "clouds without a layer");
    }
    for (int f = 0; f < 400; f++) {                                     /* a camera between two others */
        ps2_cloud_camera a, b, c, mid;
        double from[3] = { rand() % 9000, rand() % 9000, 500 + rand() % 3000 }, way[3], turn[3], more[3], p[3];
        const double t = f % 3 ? 0.5 : 1.0 / 3.0;
        for (int k = 0; k < 3; k++) { way[k] = (rand() % 200 - 100) / 10.0; turn[k] = (rand() % 628 - 314) / 100.0; more[k] = (rand() % 100 - 50) / 1000.0; }
        turn[1] *= 0.45;
        matrix(m, from, turn[0], turn[1], turn[2]);
        ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &a);
        for (int k = 0; k < 3; k++) p[k] = from[k] + way[k];
        matrix(m, p, turn[0] + more[0], turn[1] + more[1], turn[2] + more[2]);
        ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &b);
        for (int k = 0; k < 3; k++) p[k] = from[k] + t * way[k];
        matrix(m, p, turn[0] + t * more[0], turn[1] + t * more[1], turn[2] + t * more[2]);
        ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &mid);
        ps2_cloud_camera_between(&a, &b, t, &c);
        CHECK(c.ok && c.fx == a.fx && c.cy == a.cy, "no camera between two good ones");
        CHECK(ps2_cloud_camera_gap(&c, &mid) < 1e-3, "the one between them looks %.5f beside its way", ps2_cloud_camera_gap(&c, &mid));
        CHECK(fabs(c.at[0] - mid.at[0]) + fabs(c.at[1] - mid.at[1]) + fabs(c.at[2] - mid.at[2]) < 0.05, "and is in the wrong place");
        for (int k = 0; k < 3; k++) { c.ahead[k] = -a.ahead[k]; c.right[k] = a.right[k]; }
        ps2_cloud_camera_between(&a, &c, 0.5, &c);
        CHECK(!c.ok, "a camera between two that look opposite ways");
        a.ok = 0;
        ps2_cloud_camera_between(&a, &b, 0.5, &c);
        CHECK(!c.ok, "a camera out of nothing");
    }
    {   /* the layer from the game's memory */
        u8 *ram = calloc(1, 32u << 20);
        const u32 clouds = 0x20F33100u, cover = 0x01200000u, drift = 0x00E00000u, bad = 0x01FFFFF0u, odd = 0x01200002u, kinds = 0x82u, steps = 7200;
        const float high = 2800.0f * 4.92f, size = 0.8f, spread = 1.0f, moved[2] = { -49200.0f, 984.0f };
        const struct { u32 at; float is; } no[] = { { 0xC4, 0 }, { 0xC4, NAN }, { 0xC4, 1e6f }, { 0x134, 0 }, { 0x134, 9 }, { 0x138, -1 }, { 0x138, INFINITY } };
        ps2_cloud_layer l;
        if (!ram) return 1;
#define NONE(...) do { memset(&l, 1, sizeof l); CHECK(!ps2_cloud_layer_read(ram, &l) && !l.any, __VA_ARGS__); } while (0)
        CHECK(!ps2_cloud_layer_read(NULL, &l) && !l.any, "clouds without a game");
        NONE("clouds without a mission");
        memcpy(ram + 0xF33100 + 0xC0, &kinds, 4); memcpy(ram + 0xF33100 + 0xC4, &high, 4); memcpy(ram + 0xF33100 + 0x134, &size, 4); memcpy(ram + 0xF33100 + 0x138, &spread, 4);
        memcpy(ram + drift + 0x20, &moved[0], 4); memcpy(ram + drift + 0x28, &moved[1], 4); memcpy(ram + 0x4D15E0, &steps, 4);
        memcpy(ram + 0x4104D4, &clouds, 4);
        NONE("clouds without a map of them");
        memcpy(ram + 0x4104EC, &cover, 4);
        NONE("clouds without a drift");
        memcpy(ram + 0x4104D0, &drift, 4);
        CHECK(ps2_cloud_layer_read(ram, &l) && l.any && l.map == cover, "no clouds where there are some");
        CHECK(fabs(l.low - 241.7) < 0.5 && fabs(l.high - 772.2) < 0.5 && fabs(l.middle - l.low - 2800) < 0.1 && fabs(l.wide - 3626) < 1, "from %.0f m below to %.0f above %.0f, %.0f wide", l.low, l.high, l.middle, l.wide);
        CHECK(fabs(l.moved[0] + 10000) < 0.1 && fabs(l.moved[1] - 200) < 0.1 && l.age == 120, "the wind blew them %.0f, %.0f m in %.0f s", l.moved[0], l.moved[1], l.age);
        for (int i = 0; i < 40; i++) {                                  /* in some maps they come down to where one fights, never up, and the rain begins below them */
            const int rains = i == 8 || i == 28;
            const float higher = 5000.0f * 4.92f, lower = 1100.0f * 4.92f;
            double base, p[3] = { 0, 0, 0 };
            ram[0x29F377] = (u8)i;
            memcpy(ram + 0xF33100 + 0xC4, &higher, 4);
            CHECK(ps2_cloud_layer_read(ram, &l), "map %d: no clouds", i);
            base = l.middle - l.low;
            CHECK(fabs(l.high - (i == 11 ? 380 : 772.2)) < 0.5 && (fabs(base - 5000) < 0.1 || (base > 1200 && base < 2700)), "map %d: its clouds begin at %.0f m", i, base);
            CHECK((base > 4999) == !strchr("\1\2\5\10\12\13\14\17\34\37", i ? i : 99), "map %d: %.0f m is not meant for it", i, base);
            CHECK(l.flat == (i == 11) && l.showers == (i == 11), "map %d: towers and showers as in another mission", i);
            ps2_cloud_view(&l, &cam, 512, 448, &u);
            CHECK(fabs(u.lit[3] - (i == 11 ? 1 : 3.2)) < 1e-6 && (u.snow[3] > 0) == (i == 11), "map %d: towers %.1f times as high, and %s snow", i, u.lit[3], u.snow[3] > 0 ? "there is" : "no");
            for (int k = 0; rains && k < 3; k++) { p[2] = base * (k == 0 ? 0.7 : k == 1 ? 0.9 : 1.01); CHECK(fabs(ps2_cloud_game_rain(ram, NULL, p) - (k == 0 ? 1 : k == 1 ? 0.5 : 0)) < 1e-3, "map %d: rain at %.0f m", i, p[2]); }
            memcpy(ram + 0xF33100 + 0xC4, &lower, 4);
            CHECK(ps2_cloud_layer_read(ram, &l) && fabs(l.middle - l.low - 1100) < 0.1, "map %d: clouds that are low already are at %.0f m", i, l.middle - l.low);
            memcpy(ram + 0xF33100 + 0xC4, &high, 4);
        }
        {   /* over the ravines of mission 13 the sheet has a gap around each airship that hangs in it, and only there */
            const u32 objects = 0x20E80000u;
            const float calm[2] = { 0, 0 }, still[2] = { moved[0], moved[1] };
            static u8 whole[PS2_CLOUD_MAP_BYTES], gaps[PS2_CLOUD_MAP_BYTES];
            const int n = PS2_CLOUD_MAP, at[2] = { n / 2 + n / 8, n / 2 - n / 16 };     /* east of the middle, and north of it */
            const double cell = 256 * FIELD / n;
            memcpy(ram + drift + 0x20, &calm[0], 4); memcpy(ram + drift + 0x28, &calm[1], 4);
            ram[0x29F377] = 11;
            CHECK(ps2_cloud_layer_read(ram, &l) && ps2_cloud_gaps(ram, &l, NULL) == 0, "gaps without anything there");
            memcpy(ram + 0x2A1F70, &objects, 4);
            for (int i = 1; i <= 5; i++) {      /* one in the sheet, one below it, one above, something else in it, and one far away */
                const double up = i == 2 ? l.middle - l.low - 300 : i == 3 ? l.middle + l.high + 300 : l.middle + 60;
                const float p[3] = { (float)(4.92 * cell * (at[0] + 0.5 - n / 2 + (i == 5 ? n / 4 : 0))), (float)(-4.92 * up), (float)(4.92 * cell * (n / 2 - at[1] - 0.5)) };
                memcpy(ram + 0xE80000 + i * 0xA0, p, sizeof p);
                ram[0xE80000 + i * 0xA0 + 0x69] = i == 4 ? 7 : 0x41;
            }
            memset(whole, 255, sizeof whole);
            memcpy(gaps, whole, sizeof gaps);
            CHECK(ps2_cloud_gaps(ram, &l, NULL) == 2 && ps2_cloud_gaps(ram, &l, gaps) == 2, "%d airships hang in the sheet, not 2", ps2_cloud_gaps(ram, &l, NULL));
            for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
                const double near = fmin(hypot(x - at[0], y - at[1]), hypot(x - at[0] - n / 4, y - at[1])) * cell;
                const u8 *is = &gaps[2 * (y * n + x)];
                CHECK(is[1] == 255 && (near > 500 || is[0] == 0) && (near < 1600 || is[0] == 255), "%.0f m from an airship the sheet has %d of 255", near, is[0]);
            }
            {   const u8 *half = gaps + 2 * n * n;      /* and the smaller maps are those of this one */
                CHECK(half[2 * (at[1] / 2 * (n / 2) + at[0] / 2)] == 0 && half[0] == 255, "the smaller maps have no gaps");
            }
            ram[0x29F377] = 10;
            CHECK(ps2_cloud_layer_read(ram, &l) && ps2_cloud_gaps(ram, &l, NULL) == 0, "gaps in the clouds of another mission");
            memset(ram + 0x2A1F70, 0, 4); memset(ram + 0xE80000, 0, 6 * 0xA0);
            memcpy(ram + drift + 0x20, &still[0], 4); memcpy(ram + drift + 0x28, &still[1], 4);
        }
        ram[0x29F377] = 0;
        for (int i = 0; i < 5; i++) {                                   /* no wind is stronger than a storm of 70 m/s */
            const float winds[5][2] = { { 125, 0 }, { 380, 0 }, { 4938.2f, 0 }, { -900, 1200 }, { NAN, 3 } }, calm[2] = { 0, 0 };
            const double blows = 0.9 * hypot(winds[i][0], winds[i][1]) / 4.92, is = blows > 70 ? 70 / blows : 1;
            memcpy(ram + 0xF33100 + 0xD0, winds[i], 8);
            CHECK(ps2_cloud_layer_read(ram, &l) && fabs(l.moved[0] + 10000 * is) < 0.1 && fabs(l.moved[1] - 200 * is) < 0.1, "a wind of %.0f m/s moves them %.0f, %.0f m", blows, l.moved[0], l.moved[1]);
            memcpy(ram + 0xF33100 + 0xD0, calm, 8);
        }
        for (int i = 0; i < 3; i++) for (int k = 0; k < 2; k++) {
            const u32 at = i == 0 ? 0x4104D4 : i == 1 ? 0x4104EC : 0x4104D0, was = i == 0 ? clouds : i == 1 ? cover : drift;
            memcpy(ram + at, k ? &odd : &bad, 4);
            NONE("clouds from beyond the memory (%d, %d)", i, k);
            memcpy(ram + at, &was, 4);
        }
        for (u32 i = 0; i < sizeof no / sizeof *no; i++) {
            float was;
            memcpy(&was, ram + 0xF33100 + no[i].at, 4); memcpy(ram + 0xF33100 + no[i].at, &no[i].is, 4);
            NONE("clouds with %f at %x", no[i].is, no[i].at);
            memcpy(ram + 0xF33100 + no[i].at, &was, 4);
        }
        for (int cards = 100; cards <= 400; cards += 100) {             /* the opening has 100 of them, a mission 196 or more */
            ram[0xF33100 + 0x130] = (u8)cards; ram[0xF33100 + 0x131] = (u8)(cards >> 8);
            ps2_cloud_layer_read(ram, &l);
            ps2_cloud_view(&l, &cam, 512, 448, &u);
            CHECK(l.few == (cards == 100) && u.down[3] == (l.few ? 2500 : 0), "with %d cards the sky is %sclear", cards, l.few ? "" : "not ");
        }
        ram[0xF33100 + 0xC0] = 0x85;                                    /* high clouds and shadows, and none near by */
        NONE("clouds in a mission without");
        {   /* what the briefings say; only cirrus is drawn after them, and only where the game has no clouds of its own */
            static const u8 maps[18] = { 1, 2, 3, 16, 4, 5, 6, 7, 8, 9, 17, 10, 11, 18, 12, 13, 14, 15 };
            const char *says[] = { "CONDITION >\nCLOUD 025%\n06000ft\n(Cu)", "CONDITION >\nCLOUD 000%\n00000ft\n(--)", "CONDITION >\nCLOUD 010%\n15000ft\n(Ci)",
                                   "CONDITION >\nCLOUD 000%\n12000ft\n(Ci)", "CONDITION >\nCLOUD 101%\n12000ft\n(Ci)", "OPERATION >\nBLACKOUT" };
            const u32 texts = 0x00A00000u, nowhere = 0x40000000u;
            const float still[2] = { 0, 0 };
            ps2_cloud_briefing b;
            memcpy(ram + 0xF33100 + 0xD0, still, 8);
            CHECK(!ps2_cloud_briefing_read(NULL, &b) && !ps2_cloud_ice_read(NULL, &l), "a briefing without a game");
            for (int i = 0; i < 18; i++) {
                const u32 at = texts + 64u * (u32)i;
                char text[40];
                memcpy(ram + 0x3A5330 + 20 * i + 16, &at, 4);
                snprintf(text, sizeof text, "CONDITION >\nCLOUD %03d%%\n%05dft\n(Ci)", i + 1, 10000 + 100 * i);
                memcpy(ram + at, text, sizeof text);
            }
            for (int i = 0; i < 18; i++) {
                ram[0x29F377] = maps[i];
                CHECK(ps2_cloud_briefing_read(ram, &b) && fabs(b.cover - 0.01 * (i + 1)) < 1e-9 && fabs(b.height - 0.3048 * (10000 + 100 * i)) < 1e-6 && b.ice, "mission %d: %.0f %% at %.0f m", i + 1, 100 * b.cover, b.height);
                CHECK(ps2_cloud_ice_read(ram, &l) && l.any && l.ice && l.cover == b.cover && fabs(l.middle - l.low - b.height) < 1e-6 && fabs(l.moved[0] + 10000) < 0.1, "mission %d: no clouds of ice at %.0f m", i + 1, b.height);
            }
            for (int i = 0; i < 40; i++) if (!i || i > 18) {
                ram[0x29F377] = (u8)i;
                CHECK(!ps2_cloud_briefing_read(ram, &b) && !ps2_cloud_ice_read(ram, &l) && !l.any, "a briefing for map %d", i);
            }
            ram[0xF33100 + 0xC0] = 0x82;                                /* with clouds of its own these cover what the briefing says, and elsewhere what they do */
            for (int i = 0; i < 40; i++) {
                int mission = 0;
                while (mission < 18 && maps[mission] != i) mission++;
                ram[0x29F377] = (u8)i;
                if (i == 11) mission = 18;                              /* but over the ravines of mission 13 they stay where its artists put them */
                CHECK(ps2_cloud_layer_read(ram, &l) && !l.ice && fabs(l.cover - (mission < 18 ? 0.01 * (mission + 1) : 0)) < 1e-9, "map %d: its clouds are to cover %.0f %%", i, 100 * l.cover);
            }
            ram[0xF33100 + 0xC0] = 0x85;
            ram[0x29F377] = 6;                                          /* mission 7 */
            for (u32 i = 0; i < sizeof says / sizeof *says; i++) {
                const int told = i < 4;
                memcpy(ram + texts + 64 * 6, says[i], strlen(says[i]) + 1);
                CHECK(ps2_cloud_briefing_read(ram, &b) == told && (!told || b.ice == (i > 1)), "\"%s\" is not understood", says[i]);
                CHECK(ps2_cloud_ice_read(ram, &l) == (i == 2) && l.any == (i == 2), "\"%s\": %s clouds", says[i], l.any ? "" : "no");
            }
            memcpy(ram + texts + 64 * 6, says[2], strlen(says[2]) + 1);
            ram[0xF33100 + 0xC0] = 0x82;
            CHECK(!ps2_cloud_ice_read(ram, &l), "clouds of ice above those of the game");
            ram[0xF33100 + 0xC0] = 0x85;
            memcpy(ram + 0x3A5330 + 20 * 6 + 16, &nowhere, 4);
            CHECK(!ps2_cloud_briefing_read(ram, &b) && !ps2_cloud_ice_read(ram, &l), "a briefing from beyond the memory");
        }
        free(ram);
    }
    {   /* clouds of ice: streaks without a seam, as many as asked for; their layer has no towers, and its map lies across */
        static u8 ice[PS2_CLOUD_MAP * PS2_CLOUD_MAP];
        const int n = PS2_CLOUD_MAP;
        const ps2_cloud_layer thin = { .any = 1, .ice = 1, .cover = 0.1, .middle = 4500, .high = 130, .low = 220, .wide = 1300 };
        ps2_cloud_uniform v;
        int step[2] = {0}, seam[2] = {0};
        double last = 2, change[2] = {0};
        ps2_cloud_ice(ice);
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) for (int k = 0; k < 2; k++) {
            const int d = abs(ice[y * n + x] - (k ? ice[(y + 1) % n * n + x] : ice[y * n + (x + 1) % n])), edge = (k ? y : x) == n - 1;
            if (edge && d > seam[k]) seam[k] = d;
            if (!edge && d > step[k]) step[k] = d;
            change[k] += d;
        }
        CHECK(seam[0] <= step[0] && seam[1] <= step[1], "the streaks have a seam (%d and %d, inside %d and %d)", seam[0], seam[1], step[0], step[1]);
        CHECK(change[1] > 2 * change[0], "the streaks are no longer than wide: %.1f and %.1f from one place to the next", change[0] / n / n, change[1] / n / n);
        for (int percent = 5; percent <= 20; percent += 5) {            /* counted as the shader adds them up */
            const float limit = ps2_cloud_ice_limit(ice, percent / 100.0);
            int above = 0;
            for (int y = 0; y < n; y += 2) for (int x = 0; x < n; x += 2) {
                float sum = ice[y * n + x] / 255.0f;
                for (int k = 0; k < 2; k++) {
                    const float size = k ? 17 : 5, shift = k ? 0.71f : 0.37f;
                    sum += (k ? 0.3f : 0.5f) * (ice[(int)(y * size + shift * n) % n * n + (int)(x * size + shift * n) % n] / 255.0f - 0.5f);
                }
                above += sum > limit;
            }
            CHECK(fabs(400.0 * above / (n * n) - percent) < 0.5 && limit < last, "%.1f %% of the sky instead of %d", 400.0 * above / (n * n), percent);
            last = limit;
        }
        at[0] = 500; at[1] = -700; at[2] = 1500;
        matrix(m, at, 0.3, 0.2, 0);
        ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam);
        CHECK(ps2_cloud_view(&thin, &cam, 512, 448, &u) > 0, "clouds of ice are not in the picture");
        cam.at[0] += 1000 * 0.866; cam.at[1] -= 1000 * 0.5;             /* a way along them */
        ps2_cloud_view(&thin, &cam, 512, 448, &v);
        CHECK(fabs(remainder(v.map[0] - u.map[0] - 1000 / (256 * FIELD), 1)) < 1e-5 && fabs(remainder(v.map[1] - u.map[1], 1)) < 1e-5, "they lie another way");
        at[2] = 4680; matrix(m, at, 0.3, -0.2, 0);                      /* 50 m above them, looking down */
        ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam);
        CHECK(ps2_cloud_view(&thin, &cam, 512, 448, &u) > 50, "clouds of ice tower up");
    }
    {   /* the map with all its sizes */
        static u8 other[PS2_CLOUD_MAP_BYTES];
        const int n = PS2_CLOUD_MAP;
        long sum[2] = {0};
        int lo = 255, hi = 0, step = 0, seam = 0;
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {       /* how high it swells: neither flat nor with a seam */
            const int v = swell[y * n + x], a = abs(v - swell[y * n + (x + 1) % n]), b = abs(v - swell[(y + 1) % n * n + x]);
            if (v < lo) lo = v;
            if (v > hi) hi = v;
            if (x == n - 1 && a > seam) seam = a;
            if (y == n - 1 && b > seam) seam = b;
            if (x < n - 1 && a > step) step = a;
        }
        CHECK(lo < 64 && hi > 192 && seam <= step, "the swell is flat (%d to %d) or has a seam (%d, inside %d)", lo, hi, seam, step);
        for (int full = 0; full < 2; full++) {
            memset(game, full ? 255 : 0, sizeof game);
            ps2_cloud_map(game, swell, more, 0, 0, map);
            for (u32 i = 0; i < PS2_CLOUD_MAP_BYTES; i += 2) CHECK(map[i] == game[0], "a sky %s clouds is not even", full ? "full of" : "without");
        }
        for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) game[y * 256 + x] = (u8)(rand() % 256 * (rand() % 3 > 0));
        ps2_cloud_map(game, swell, more, 0, 0, map);
        {   static u8 there[256 * 256];                                /* another map of the same, 77 fields east and 200 south */
            int off = 0;
            for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) there[((y + 200) & 255) * 256 + ((x + 77) & 255)] = game[y * 256 + x];
            ps2_cloud_map(there, swell, more, 0, 0, other);
            for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) off += other[2 * (((y + 400) % n) * n + (x + 154) % n)] != map[2 * (y * n + x)];
            CHECK(!off, "%d places differ when the map begins elsewhere", off);
            off = 0;
            ps2_cloud_map(game, swell, more, 0, 1, other);                       /* few clouds: where there are half as many, and as thick at most */
            for (int i = 0; i < n * n; i++) off += abs(other[2 * i] - (map[2 * i] > 127 ? 2 * map[2 * i] - 255 : 0)) > 2 || other[2 * i + 1] != map[2 * i + 1];
            CHECK(!off, "%d places have more or less than a few clouds", off);
        }
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) for (int k = 0; k < 2; k++) sum[k] += map[2 * (y * n + x) + k];
        for (int k = 0; k < 2; k++)                                     /* the last size is one place: the mean of all */
            CHECK(fabs(map[PS2_CLOUD_MAP_BYTES - 2 + k] - (double)sum[k] / (n * n)) < 3, "the smallest map has %d, not %.0f", map[PS2_CLOUD_MAP_BYTES - 2 + k], (double)sum[k] / (n * n));
    }
    {   /* as many clouds as a briefing says: the game's own shrink or grow, new ones come where it has none, and nowhere is it empty or full for miles */
        static const int covers[] = { 5, 10, 25, 50, 80, 95, 100 };
        const int n = PS2_CLOUD_MAP;
        int lo = 255, hi = 0, step = 0, seam = 0;
        for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
            const int v = more[y * n + x], a = abs(v - more[y * n + (x + 1) % n]), b = abs(v - more[(y + 1) % n * n + x]);
            lo = v < lo ? v : lo; hi = v > hi ? v : hi;
            if (x == n - 1 && a > seam) seam = a;
            if (y == n - 1 && b > seam) seam = b;
            if (x < n - 1 && y < n - 1) step = a > step ? a : b > step ? b : step;
        }
        CHECK(lo < 64 && hi > 192 && seam <= step, "where new clouds come is all alike (%d to %d) or has a seam (%d, inside %d)", lo, hi, seam, step);
        for (int kind = 0; kind < 3; kind++) {          /* round clouds everywhere; only in the west; a blue sky */
            for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++)
                game[y * 256 + x] = kind < 2 && (!kind || x < 128) && hypot(x % 32 - 16 + 5 * sin(y / 32 * 2.1), y % 32 - 16) < 11 ? 255 : 0;
            for (u32 c = 0; c < sizeof covers / sizeof *covers; c++) {
                const double want = covers[c] / 100.0;
                static double across[PS2_CLOUD_MAP];
                double side[2] = {0}, all = 0, kept = 0, least = 255, most = 0, full = 0, edge = 0;
                memset(across, 0, sizeof across);
                ps2_cloud_map(game, swell, more, want, 0, map);
                for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
                    const int v = map[2 * (y * n + x)];
                    across[x] += abs(v - map[2 * (y * n + (x + 1) % n)]) / (double)n;
                    all += v > 0;
                    full += v == 255;
                    side[x / (n / 2)] += v > 0;
                    kept += v > 0 && game[y / 2 * 256 + x / 2];
                    least = v < least ? v : least; most = v > most ? v : most;
                    CHECK(map[2 * (y * n + x) + 1] == swell[y * n + x], "how high they swell has changed");
                }
                all /= n * n;
                for (int x = 0; x < n - 1; x++) edge = fmax(edge, across[x]);
                CHECK(fabs(all - want) < 0.05 && across[n - 1] <= 1.1 * edge, "%.0f %% of the sky instead of %d; at the seam it changes by %.1f, inside by %.1f", 100 * all, covers[c], across[n - 1], edge);
                for (int k = 0; k < 2 && c > 1; k++) CHECK(side[k] / (n * n / 2) > 0.45 * want && 1 - side[k] / (n * n / 2) >= 0.3 * (1 - want), "%d %%: the %s has %.0f", covers[c], k ? "east" : "west", 200 * side[k] / (n * n));
                CHECK(kind || c > 2 || kept / n / n > 0.85 * all, "%d %%: only %.0f of 100 parts are where the game has clouds", covers[c], 100 * kept / n / n / all);
                CHECK(c < 6 ? least == 0 && most == 255 : least >= 127 && most > 240 && full < 0.5 * n * n, "%d %%: from %.0f to %.0f thick, and so on %.0f of 100 places", covers[c], least, most, 100 * full / n / n);
            }
        }
    }
    {   /* a closed layer hides what is behind it, and one that is all but closed has holes */
        const int n = PS2_CLOUD_MAP;
        const float up[3] = { 0, 0, 1 };
        for (int closed = 0; closed < 2; closed++) {
            int through = 0, bright = 0;
            memset(game, 0, sizeof game);
            ps2_cloud_map(game, swell, more, closed ? 1.0 : 0.9, 0, map);
            sky = (ps2_cloud_layer){ .any = 1, .cover = closed ? 1.0 : 0.9, .middle = 3000, .high = 770, .low = 240, .wide = 3600 };
            for (int i = 0; i < 2500; i++) {
                ps2_cloud_flight fly = {0};
                double p[3] = { (i % 50) * 2131.0, (i / 50) * 2131.0, 500 };
                ps2_cloud_fly(&fly, &sky, map, noise, p, up, 1);
                through += fly.light > 0.6;
                bright += fly.light > 0.1;
            }
            CHECK(closed ? !through && bright < 400 : through > 200 && bright > 600, "%d of 2500 places below %s clouds are in the sun, and %d get some of it", through, closed ? "closed" : "broken", bright);
            ps2_cloud_view(&sky, &cam, 512, 448, &u);
            CHECK(u.sun[3] == closed && n, "the shader takes them for %s", closed ? "broken" : "closed");
        }
    }
    {   /* a ceiling made of blocks: its borders, straight in the game's map, wander off and come back, and it still repeats */
        const int n = PS2_CLOUD_MAP;
        double sum = 0, square = 0;
        int lines = 0, step = 0, seam = 0, solid = 0;
        for (int y = 0; y < 256; y++) for (int x = 0; x < 256; x++) game[y * 256 + x] = x / 64 & 1 ? 255 : 0;
        ps2_cloud_map(game, swell, more, 0, 0, map);
        for (int y = 0; y < n; y++) {
            int border = 0;
            for (int x = 0; x < n; x++) {
                const int v = map[2 * (y * n + x)], a = abs(v - map[2 * (y * n + (x + 1) % n)]), b = abs(v - map[2 * ((y + 1) % n * n + x)]);
                if (x == n - 1 && a > seam) seam = a;
                if (y == n - 1 && b > seam) seam = b;
                if (x < n - 1 && y < n - 1) step = a > step ? a : b > step ? b : step;
                if (!border && x > 64 && x < 192 && v > 127) border = x;
                solid += v == 255;
            }
            if (border) { lines++; sum += border; square += border * border; }
        }
        CHECK(lines == n && sqrt(square / n - sum / n * sum / n) > 3 && fabs(sum / n - 128) < 8, "the border is %.1f places round %.0f", sqrt(square / n - sum / n * sum / n), sum / n);
        CHECK(seam <= step && solid > n * n / 3, "the ceiling has a seam (%d, inside %d) or holes (%d places are solid)", seam, step, solid);
    }
    {   /* a cloud is where the game's own rule for the rain has it: 2 fields to the east and 8 to the north */
        static const float sun[3] = { 0, 0, 1 };
        const int n = PS2_CLOUD_MAP, east = n / 2 + 4, south = n / 2 - 16;
        int core = 0, holes = 0, thin = 0, still = 0, aside = 0;
        one_cloud(2, 8);
        for (int a = 0; a < 40; a++) for (int b = 0; b < 40; b++)
            aside += map[2 * ((south + a) * n + east + b)] != map[2 * ((south + a) * n + east - 1 - b)]
                   || map[2 * ((south + a) * n + east + b)] != map[2 * ((south - 1 - a) * n + east + b)];
        CHECK(!aside && map[2 * (south * n + east)] == 255, "the round cloud is not round its place on the map: %d", aside);
        for (int i = 0; i < 12000; i++) {
            const double off = 14.0 * rand() / RAND_MAX, turn = 6.2832 * rand() / RAND_MAX, high = 3500.0 * rand() / RAND_MAX - 500;
            double p[3] = { (2 + off * sin(turn)) * FIELD, (8 + off * cos(turn)) * FIELD, 3000 + high };
            ps2_cloud_flight a = {0}, b = {0}, c = {0};
            sky.age = 50; sky.moved[0] = sky.moved[1] = 0;
            ps2_cloud_fly(&a, &sky, map, noise, p, sun, 10);
            CHECK(a.inside >= 0 && a.inside <= 1, "%.2f of a cloud", a.inside);
            if (off > 9.1 || high > TOP - 3000 || high < -240) CHECK(a.inside == 0, "a cloud %.1f fields from its middle, %.0f m above it: %.2f", off, high, a.inside);
            if (off < 3.5 && fabs(high) < 80) { core++; holes += a.inside < 0.3f; }
            ps2_cloud_fly(&b, &sky, map, noise, p, sun, 99);            /* it stands still while the game does */
            CHECK(a.inside == b.inside && a.light == b.light, "it changed in a pause");
            sky.age = 80;
            ps2_cloud_fly(&c, &sky, map, noise, p, sun, 10);
            if (a.inside > 0 && a.inside < 1) { thin++; still += c.inside == a.inside; }
        }
        CHECK(core > 50 && holes < core / 10, "%d of %d places in the middle of the cloud are holes", holes, core);
        CHECK(thin > 50 && still < thin / 20, "%d of %d places at its edge are the same after 30 seconds", still, thin);
        {   /* under a full sky a few towers stand out of the layer; with few clouds none is where the camera is */
            int tall[3] = {0}, near = 0;
            memset(game, 255, sizeof game);
            ps2_cloud_map(game, swell, more, 0, 0, map);
            for (int i = 0; i < 6000; i++) for (int k = 0; k < 3; k++) {
                double p[3] = { 107000.0 * rand() / RAND_MAX, 107000.0 * rand() / RAND_MAX, 3000 + 770 * (k == 0 ? 0.3 : k == 1 ? 1.5 : 2.2) };
                ps2_cloud_flight a = {0}, b = {0};
                ps2_cloud_fly(&a, &sky, map, noise, p, sun, 10);
                tall[k] += a.inside > 0;
                sky.few = 1;
                ps2_cloud_fly(&b, &sky, map, noise, p, sun, 10);
                near += b.inside > 0;
                sky.few = 0;
            }
            CHECK(tall[0] > 5000 && tall[1] > 60 && tall[1] < 1500 && tall[2] > 0 && tall[2] < tall[1], "of 6000 places %d are in the layer, %d and %d in towers", tall[0], tall[1], tall[2]);
            CHECK(!near, "the camera is in one of the few clouds");
        }
    }
    {   const int n = PS2_CLOUD_NOISE;
        for (int c = 0; c < 4; c++) {
            int lo = 255, hi = 0, seam = 0, middle = 0;
            for (int a = 0; a < n; a++) for (int b = 0; b < n; b++) for (int x = 0; x < n; x++) {
                int v = noise[4 * ((a * n + b) * n + x) + c];
                if (v < lo) lo = v;
                if (v > hi) hi = v;
                if (x == n - 1) seam = seam > abs(v - noise[4 * ((a * n + b) * n) + c]) ? seam : abs(v - noise[4 * ((a * n + b) * n) + c]);
                if (x == n / 2) middle = middle > abs(v - noise[4 * ((a * n + b) * n + x - 1) + c]) ? middle : abs(v - noise[4 * ((a * n + b) * n + x - 1) + c]);
            }
            CHECK(lo < 70 && hi > 180, "noise %d is flat: %d to %d", c, lo, hi);
            CHECK(seam <= 2 * middle + 8, "noise %d has a seam: %d, inside %d", c, seam, middle);
        }
    }
    /* flying through one cloud, with the sun straight above */
    {   static const float sun[3] = { 0, 0, 1 };
        const double craft[3][3] = { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } };      /* level, to the north */
        ps2_cloud_flight fly = {0}, under = {0};
        ps2_glass_uniform g, look;
        double wettest = 0, before = -1, darkest = 1, p[3] = { 0, -8000, 3000 }, low[3] = { 0, 0, 500 };
        double landed = 0, soaked = 0, dry = 0, bare = 0;
        int edge = 0, deep = 0, after = 0;
        float last, lens = 0;
        one_cloud(0, 0);
        for (int f = 0; f <= 60 * 80; f++) {
            float was = fly.wet, lit = fly.light;
            p[1] = -8000 + 200.0 * f / 60;                                  /* 200 m a second */
            ps2_cloud_fly(&fly, &sky, map, noise, p, sun, 100 + f / 60.0);
            if (p[1] < -9.1 * FIELD) CHECK(fly.wet == 0 && fly.inside == 0, "wet before the cloud, at %.0f m", p[1]);
            if (f) CHECK(fabs(fly.wet - was) < 0.03 && fabs(fly.light - lit) < 0.1, "water or light jumped at %.0f m", p[1]);
            if (fly.wet > wettest) wettest = fly.wet;
            if (!landed && fly.rain > 0.5f) landed = p[1];
            if (!soaked && fly.wet > 0.5f) soaked = p[1];
            if (soaked && !bare && fly.rain < 0.1f) bare = p[1];
            if (soaked && !dry && fly.wet < 0.1f) dry = p[1];
            /* on a camera outside: there at once, as many for a second behind the cloud, and gone in another */
            deep = fly.inside > 0.3f ? deep + 1 : 0;
            if (deep > 30) CHECK(fly.lens > 0.9f, "the lens is dry in the cloud at %.0f m: %.2f", p[1], fly.lens);
            if (fly.inside > 0.05f) { edge = f; lens = fly.lens; }
            else if (edge && f - edge < 70) CHECK(fly.lens == lens, "drops on the lens go too early, at %.0f m", p[1]);
            else if (edge && f - edge > 125) { after++; CHECK(fly.lens == 0, "drops on the lens at %.0f m, long after the cloud", p[1]); }
            CHECK(fly.rain >= 0 && fly.rain <= 1, "rain out of range at %.0f m", p[1]);
            if (fly.light < darkest) darkest = fly.light;
            CHECK(fly.wet >= 0 && fly.wet <= 1 && fly.light >= 0 && fly.light <= 1.0001, "out of range at %.0f m", p[1]);
        }
        CHECK(wettest > 0.8 && darkest < 0.1, "the cloud hardly wets (%.2f) or darkens (%.2f)", wettest, darkest);
        CHECK(fly.wet == 0 && fly.light > 0.99, "still wet (%.2f) or dark (%.2f) far behind the cloud", fly.wet, fly.light);
        CHECK(fabs(fly.speed - 200) < 2, "speed %.0f", fly.speed);
        CHECK(landed && landed < soaked - 40, "drops land at %.0f m, the glass is wet at %.0f m", landed, soaked);
        CHECK(lens > 0 && after > 100, "no drops on the lens");
        CHECK(bare && dry && bare < dry, "specks are gone at %.0f m, the glass is dry at %.0f m", bare, dry);
        CHECK(fabs(fly.run - 80) < 0.5, "in 80 seconds the water ran for %.2f", fly.run);
        {   /* the same way through a cloud of snow: as dense and as dark, and nothing gets wet */
            ps2_cloud_flight snow = { .snow = 1 };
            double most = 0, dim = 1;
            for (int f = 0; f <= 60 * 80; f++) {
                p[1] = -8000 + 200.0 * f / 60;
                ps2_cloud_fly(&snow, &sky, map, noise, p, sun, 100 + f / 60.0);
                CHECK(snow.wet == 0 && snow.rain == 0 && snow.lens == 0, "water from snow at %.0f m: %.2f %.2f %.2f", p[1], snow.wet, snow.rain, snow.lens);
                most = fmax(most, snow.inside);
                dim = fmin(dim, snow.light);
            }
            CHECK(most > 0.5 && dim == darkest, "a cloud of snow is thinner (%.2f) or lighter (%.2f, not %.2f)", most, dim, darkest);
            /* and glass that was wet before dries in it */
            snow.wet = snow.rain = snow.lens = 1.0f;
            for (int f = 0; f <= 60 * 5; f++) {
                p[1] = -500 + 200.0 * f / 60;
                ps2_cloud_fly(&snow, &sky, map, noise, p, sun, 200 + f / 60.0);
            }
            CHECK(snow.wet == 0 && snow.rain < 0.01 && snow.lens == 0, "still wet after 5 seconds in snow: %.2f %.2f %.2f", snow.wet, snow.rain, snow.lens);
            p[1] = 8000;
        }
        for (int fast = 0; fast < 2; fast++) {      /* the same pace at three times the speed, a quarter of it when hardly moving */
            double q[3] = { 0, 20000, 3000 };
            for (int f = 0; f <= 60 * 10; f++) {
                q[1] = 20000 + (fast ? 600.0 : 30.0) * f / 60;
                if (f == 60 * 4) before = under.run;
                ps2_cloud_fly(&under, &sky, map, noise, q, sun, 1000 * (fast + 1) + f / 60.0);
            }
            CHECK(fabs(under.run - before - (fast ? 6.0 : 1.5)) < 0.1, "at %d m/s the water ran %.2f in 6 seconds", fast ? 600 : 30, under.run - before);
        }
        memset(&under, 0, sizeof under);
        ps2_cloud_fly(&under, &sky, map, noise, low, sun, 0);
        CHECK(under.light < 0.2 && under.inside == 0, "no shadow under the cloud: %.2f", under.light);
        low[0] = 5000;
        ps2_cloud_fly(&under, &sky, map, noise, low, sun, 0.1);
        CHECK(under.light > 0.99, "shadow beside the cloud: %.2f", under.light);
        last = fly.wet = 0.5f;
        before = fly.run;
        ps2_cloud_fly(&fly, &sky, map, noise, p, sun, fly.seconds);
        CHECK(fly.wet == last && fly.run == before, "the same picture again moved the water");
        /* the water stays on the glass when the pilot looks around */
        matrix(m, p, 0, 0, 0);
        ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam);
        ps2_cloud_glass(&fly, &cam, craft, sun, &g);
        CHECK(fabs(g.side[0] - 1) < 1e-5 && fabs(g.wind[1] - 0.3802) < 0.0001 && fabs(g.wind[2] - 0.9249) < 0.0001
              && fabs(g.over[2] - 0.3802) < 0.0001 && fabs(g.over[1] + 0.9249) < 0.0001, "the wind comes from the wrong side, or not from LOW in glass.glsl");
        matrix(m, p, 0.7, 0.2, 0);
        ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam);
        ps2_cloud_glass(&fly, &cam, craft, sun, &look);
        for (int k = 0; k < 3; k++) {
            double back = look.wind[0] * cam.right[k] + look.wind[1] * cam.down[k] + look.wind[2] * cam.ahead[k];
            double want = cos(0.39) * craft[2][k] + sin(0.39) * craft[1][k];
            CHECK(fabs(back - want) < 1e-5, "the water turns with the pilot's head");
        }
    }
    /* the sea by the game's camera, and by the one solved from the ground's corners */
    {   static const double look[5][3] = { { 0.4, -0.15, 0.1 }, { -2.0, -0.5, 1.2 }, { 1.1, -1.3, -0.4 }, { 3.0, 0.02, 0 }, { 0, -1.57, 2 } };
        static ps2_sea_point p[6561];
        static ps2_sea_uniform ours, theirs;
        ps2_sea_camera solved, own;
        for (int i = 0; i < 5; i++) {
            double from[3] = { 1234, -5678, 300 + 700 * i };
            u32 n = 0;
            matrix(m, from, look[i][0], look[i][1], look[i][2]);
            ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam);
            for (int k = 0; k < 6561; k++) {
                double v[3] = { (k % 81 - 40) * 250.0, (k / 81 - 40) * 250.0, -from[2] }, x = 0, y = 0, z = 0, q;
                for (int c = 0; c < 3; c++) { x += v[c] * cam.right[c]; y += v[c] * cam.down[c]; z += v[c] * cam.ahead[c]; }
                if (z < 20) continue;
                x = 256 + 342.8 * x / z;
                y = 224 + 533.2 * y / z;
                if (x < -100 || x > 612 || y < -100 || y > 548) continue;
                q = 1 / (4.92 * z);
                p[n++] = (ps2_sea_point){ (float)(floor(x * 16 + 0.5) / 16), (float)(floor(y * 16 + 0.5) / 16),
                                          (float)((from[0] + v[0]) * 4.92 / 131072 * q), (float)((from[1] + v[1]) * 4.92 / 131072 * q), (float)q };
            }
            CHECK(ps2_sea_solve(p, n, 512, 448, 533.2f / 342.8f * 512 / 448, &solved, &theirs), "look %d: no camera from %u points", i, n);
            ps2_cloud_to_sea(&cam, &own, &ours);
            CHECK(own.ok && ours.eye[3] == 1.0f, "look %d: no sea", i);
            CHECK(fabs(own.height - solved.height) < 2 && fabs(own.focal / solved.focal - 1) < 0.01
                  && fabs(own.pixel_shape / solved.pixel_shape - 1) < 0.001, "look %d: %.1f m up, not %.1f", i, own.height, solved.height);
            for (int c = 0; c < 3; c++)
                CHECK(fabs(own.up[c] - solved.up[c]) + fabs(own.east[c] - solved.east[c]) + fabs(own.north[c] - solved.north[c]) < 0.01
                      && fabs(ours.eye[c] - theirs.eye[c]) < 3, "look %d: another direction or place", i);
            for (int y = 0; y < 448; y += 32) for (int x = 0; x < 512; x += 32) {
                double a[3], b[3];
                for (int c = 0; c < 3; c++) {
                    const float *r = c == 0 ? ours.px : c == 1 ? ours.py : ours.pq, *s = c == 0 ? theirs.px : c == 1 ? theirs.py : theirs.pq;
                    a[c] = r[0] * x + r[1] * y + r[2];
                    b[c] = s[0] * x + s[1] * y + s[2];
                }
                if (b[2] < 1 / (4.92 * 20 * from[2])) continue;             /* sky, or too far off to compare */
                CHECK(hypot(a[0] / a[2] - b[0] / b[2], a[1] / a[2] - b[1] / b[2]) < 0.05 * hypot(from[2], hypot(b[0] / b[2], b[1] / b[2])),
                      "look %d: at %d, %d the sea is %.0f, %.0f m away and not %.0f, %.0f", i, x, y, a[0] / a[2], a[1] / a[2], b[0] / b[2], b[1] / b[2]);
            }
            for (int y = 16; y < 448; y += 32) for (int x = 16; x < 512; x += 32) {     /* the angle above the horizon */
                double to[3] = { (x - ours.ray[2]) * ours.ray[0], (y - ours.ray[3]) * ours.ray[1], 1 }, up = 0, world = 0;
                for (int c = 0; c < 3; c++) {
                    const double *axis = c == 0 ? cam.right : c == 1 ? cam.down : cam.ahead;
                    up += to[c] * ours.rise[c];
                    world += to[c] * axis[2];
                }
                CHECK(fabs(up - world) < 1e-6, "look %d: at %d, %d the horizon is somewhere else", i, x, y);
            }
        }
        cam.at[2] = -5;
        ps2_cloud_to_sea(&cam, &own, &ours);
        CHECK(own.ok && own.height == 1.0, "a camera below the waves is not put above them");
        cam.ok = 0;
        ps2_cloud_to_sea(&cam, &own, &ours);
        CHECK(!own.ok && ours.eye[3] == 0.0f, "a sea without a camera");
    }
    {   u8 *ram = calloc(1, 32u << 20);         /* where the game keeps the colours of its clouds */
        const u8 of[12] = { 156, 158, 207, 0, 1, 16, 62, 0, 208, 209, 225, 0 };
        const u32 at = 0x20F33100u, bad = 0x01FFFF00u;
        float lit[3] = { 0.5f, 0.6f, 0.7f }, dark[3] = { 0.1f, 0.2f, 0.3f };
        if (!ram) return 1;
        CHECK(!ps2_cloud_game_light(NULL, lit, dark) && !ps2_cloud_game_light(ram, lit, dark), "light without a mission");
        memcpy(ram + 0x4104D4, &bad, 4);
        CHECK(!ps2_cloud_game_light(ram, lit, dark) && lit[0] == 0.5f && lit[2] == 0.7f && dark[1] == 0.2f, "light from beyond the memory");
        memcpy(ram + 0x4104D4, &at, 4);
        memcpy(ram + 0xF33100 + 0x120, of, sizeof of);
        CHECK(ps2_cloud_game_light(ram, lit, dark) && fabsf(lit[0] * 255 - 208) < 0.01f && fabsf(lit[1] * 255 - 209) < 0.01f && fabsf(lit[2] * 255 - 225) < 0.01f,
              "sunlit clouds are %.0f %.0f %.0f", lit[0] * 255, lit[1] * 255, lit[2] * 255);
        CHECK(fabsf(dark[0] * 255 - 1) < 0.01f && fabsf(dark[1] * 255 - 16) < 0.01f && fabsf(dark[2] * 255 - 62) < 0.01f, "their shadow is %.0f %.0f %.0f", dark[0] * 255, dark[1] * 255, dark[2] * 255);
        free(ram);
    }
    {   /* where it rains, by the game's own rule: made-up weather in its memory */
        u8 *ram = calloc(1, 32u << 20);
        const u32 clouds = 0x20F33100u, cover = 0x01200000u, drift = 0x00E00000u, bad = 0x01FFFF00u;
        const float high = 2000.0f * 4.92f, none = 0.0f, moved[2] = { 4096.0f, -2048.0f };
        const double cell = 2048.0 / 4.92, wide = 256 * cell;
        double p[3] = { 700, -900, 500 }, q[3];
        if (!ram) return 1;
        CHECK(ps2_cloud_game_rain(NULL, NULL, p) == 0, "rain without a game");
        memset(ram + 64, 255, 65536);           /* what lies where no pointer should lead */
        for (int map = 0; map < 36; map++) {
            const int patches = map == 1 || map == 31, everywhere = map == 8 || map == 28;
            const double up = map == 1 ? 1900 : map == 8 ? 1300 : 2000;         /* these two come down */
            memset(ram + 0x4104D0, 0, 0x20);
            ram[0x29F377] = (u8)map;
            CHECK(ps2_cloud_game_rain(ram, NULL, p) == 0, "map %d: rain without clouds", map);
            memcpy(ram + 0x4104D4, &bad, 4);
            CHECK(ps2_cloud_game_rain(ram, NULL, p) == 0, "map %d: rain from beyond the memory", map);
            memcpy(ram + 0x4104D4, &clouds, 4);
            memcpy(ram + 0xF33100 + 0xC4, &none, 4);
            CHECK(ps2_cloud_game_rain(ram, NULL, p) == 0, "map %d: rain from clouds on the ground", map);
            memcpy(ram + 0xF33100 + 0xC4, &high, 4);
            CHECK(ps2_cloud_game_rain(ram, NULL, p) == everywhere, "map %d: it rains %.2f without a map of the clouds", map, ps2_cloud_game_rain(ram, NULL, p));
            memcpy(ram + 0x4104EC, &cover, 4);
            memcpy(ram + 0x4104D0, &drift, 4);
            memset(ram + drift + 0x20, 0, 12);
            memset(ram + cover, 255, 65536);
            for (int k = 0; k <= 24; k++) {                             /* it ends a little below the clouds */
                double want = fmin(fmax((1.0 - 100.0 * k / up) / (everywhere ? 0.2 : 0.1), 0), 1);
                p[2] = 100.0 * k;
                CHECK(fabs(ps2_cloud_game_rain(ram, NULL, p) - (patches || everywhere ? want : 0)) < 1e-6, "map %d: at %.0f m it rains %.2f", map, p[2], ps2_cloud_game_rain(ram, NULL, p));
            }
            p[2] = 500;
            if (!patches) continue;
            memset(ram + cover, 0, 65536);                              /* one thick cloud, 2 fields east and 8 north */
            ram[cover + 120 * 256 + 130] = 255;
            for (int k = 0; k < 3; k++) {                               /* it drifts, and the map repeats */
                const double x = 2 * cell - (k == 1 ? 2 * cell : 0) + (k == 2 ? wide : 0), y = 8 * cell + (k == 1 ? cell : 0) - (k == 2 ? wide : 0);
                static const double off[6][3] = { { 0, 0, 1 }, { 0.5, 0, 0.5 }, { 0, -0.25, 0.75 }, { -0.5, 0.5, 0.25 }, { 1, 0, 0 }, { 0, 1, 0 } };
                if (k == 1) { memcpy(ram + drift + 0x20, &moved[0], 4); memcpy(ram + drift + 0x28, &moved[1], 4); }
                else memset(ram + drift + 0x20, 0, 12);
                for (int i = 0; i < 6; i++) {
                    q[0] = x + off[i][0] * cell; q[1] = y + off[i][1] * cell; q[2] = 500;
                    CHECK(fabs(ps2_cloud_game_rain(ram, NULL, q) - off[i][2]) < 1e-3, "map %d: %.0f, %.0f m east and north it rains %.2f, not %.2f", map, q[0], q[1], ps2_cloud_game_rain(ram, NULL, q), off[i][2]);
                }
            }
            memset(ram + drift + 0x20, 0, 12);
            memset(ram + cover, 128, 65536);                            /* never harder than in the game, nor where no cloud is drawn */
            for (int i = 0; i < 4; i++) {
                static const u8 is[4] = { 0, 60, 128, 255 };
                static u8 over[PS2_CLOUD_MAP_BYTES];
                const double want = (is[i] < 128 ? is[i] : 128) / 255.0;
                memset(over, 0, sizeof over);
                over[2 * (300 * PS2_CLOUD_MAP + 200)] = is[i];
                q[0] = (200.5 / 2 - 128) * cell; q[1] = (128 - 300.5 / 2) * cell; q[2] = 500;
                CHECK(fabs(ps2_cloud_game_rain(ram, over, q) - want) < 1e-3, "map %d: below a cloud %d thick it rains %.2f, not %.2f", map, is[i], ps2_cloud_game_rain(ram, over, q), want);
                q[0] += 0.6 * cell;
                CHECK(ps2_cloud_game_rain(ram, over, q) == 0, "map %d: it rains beside the cloud", map);
            }
            q[0] = NAN;
            CHECK(ps2_cloud_game_rain(ram, NULL, q) == 0, "rain nowhere");
        }
        free(ram);
    }
    {   /* from dry air into rain, up into the cloud above, down again and out; 60 pictures a second */
        static const float sun[3] = { 0, 0, 1 };
        static const double craft[3][3] = { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } };
        ps2_cloud_flight fly = {0}, snow = { .snow = 1 }, far = {0};
        ps2_glass_uniform g;
        double p[3] = { 0, 0, 1000 }, was[3] = {0}, through = 0, spray = 0;
        one_cloud(0, 10);
        for (int f = 0; f <= 60 * 40; f++) {
            const double t = f / 60.0;
            const float wet = fly.wet, lens = fly.lens, shower = fly.shower;
            if (f) p[1] += 200.0 / 60;
            p[2] = t > 15 && t < 25 ? 3000 : 1000;                      /* a jump this small is still the same flight */
            if (t > 15 && t < 25) p[1] = 4000 + 200.0 * (t - 20);
            snow.falls = fly.falls = t > 5 && t < 30 && p[2] < 2000;
            fly.held = t > 12 && t < 13;
            if (f && fabs(p[2] - was[2]) > 1) { fly.at[1] = p[1] - 200.0 / 60; fly.at[2] = snow.at[2] = p[2]; snow.at[1] = fly.at[1]; }
            ps2_cloud_fly(&fly, &sky, map, noise, p, sun, 100 + t);
            ps2_cloud_fly(&snow, &sky, map, noise, p, sun, 100 + t);
            memcpy(was, p, sizeof was);
            CHECK(snow.shower == 0 && snow.wet == 0 && snow.rain == 0 && snow.lens == 0, "snow wets after %.1f s", t);
            CHECK(fly.wet >= 0 && fly.wet <= 1 && fly.lens >= 0 && fly.lens <= 1 && fly.shower >= 0 && fly.shower <= 1 && fly.mist >= 0 && fly.mist <= 1, "out of range after %.1f s", t);
            CHECK(fabs(fly.wet - wet) < 0.05 && fabs(fly.lens - lens) < 0.2 && fabs(fly.shower - shower) < 0.05, "water jumped after %.1f s", t);
            if (t <= 5) CHECK(fly.shower == 0 && fly.wet == 0 && fly.lens == 0, "wet before the rain");
            if (t > 6 && t < 15) CHECK(fly.shower > 0.8f && fly.lens > 0.8f && fly.mist < 0.01f && fly.rain < 0.01f, "after %.1f s of rain: %.2f, lens %.2f, spray %.2f %.2f", t - 5, fly.shower, fly.lens, fly.mist, fly.rain);
            if (t > 8 && t < 15) CHECK(fly.wet > 0.9f, "the canopy is hardly wet in the rain: %.2f", fly.wet);
            if (t > 18 && t < 22) { CHECK(fly.shower < 0.01f && fly.lens > 0.9f && fly.mist == fly.lens && fly.wet > 0.9f, "the rain goes on in the cloud: %.2f", fly.shower); spray = fmax(spray, fly.rain); }
            if (t > 28 && t < 30) CHECK(fly.shower > 0.9f && fly.mist < 0.06f && fly.rain < 0.1f && fly.wet > 0.9f, "spray out of the cloud, at %.1f s: %.2f %.2f", t, fly.mist, fly.rain);
            if (t > 38) CHECK(fly.shower < 0.001f && fly.wet == 0 && fly.lens == 0 && fly.mist == 0, "still wet %.1f s behind the rain", t - 30);
            /* the drops come from ahead and a little from above, and hang in the air during a pause */
            if (t > 1) CHECK(fabs(fly.toward[1] - 0.99899) < 1e-3 && fabs(fly.toward[2] - 0.04495) < 1e-3 && fabs(fly.toward[0]) < 1e-6, "the rain comes from %.3f %.3f %.3f", fly.toward[0], fly.toward[1], fly.toward[2]);
            if (f > 1) CHECK(fabs(fmod(fly.through - through + 4096, 4096) - (fly.held ? 0 : 200.202 / 60)) < 1e-3, "after %.1f s the rain has come %.3f m nearer", t, fly.through - through);
            through = fly.through;
        }
        CHECK(spray > 0.9, "no spray in the cloud: %.2f", spray);
        fly.shower = 0.7f; fly.inside = 0.3f; fly.mist = 0.2f;
        for (int i = 0; i < 40; i++) {                                  /* whichever way the camera looks, and the aircraft flies */
            const double yaw = 0.4 * i, pitch = 0.07 * (i % 13 - 6), steep = 1.57 * (i % 9 - 4) / 4;
            double back[2] = {0}, up = 0, one = 0, across = 0;
            fly.toward[0] = cos(steep) * sin(1.1 * i); fly.toward[1] = cos(steep) * cos(1.1 * i); fly.toward[2] = sin(steep);
            matrix(m, p, yaw, pitch, 0.3 * i);
            ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam);
            ps2_cloud_glass(&fly, &cam, craft, sun, &g);
            for (int k = 0; k < 3; k++) {
                const double *axis = k == 0 ? cam.right : k == 1 ? cam.down : cam.ahead;
                back[0] += g.rain[k] * axis[0]; back[1] += g.rain[k] * axis[1];
                up += g.fall[k] * axis[2];
                one += g.fall[k] * g.fall[k];
                across += g.fall[k] * g.rain[k];
            }
            CHECK(fabs(back[0] - fly.toward[0]) < 1e-3 && fabs(back[1] - fly.toward[1]) < 1e-3, "look %d: the rain comes from elsewhere", i);
            CHECK(fabs(one - 1) < 1e-3 && fabs(across) < 1e-3 && (fabs(up) < 1e-3 || cos(steep) < 0.06), "look %d: its other axis is %.3f long, %.3f along the first and rises %.3f", i, sqrt(one), across, up);
            CHECK(g.rain[3] == 0.7f && g.air[0] == 0.3f && g.air[1] == 0.2f && g.fall[3] == (float)fly.through, "look %d: other rain than there is", i);
        }
        far.falls = 1;                                                  /* a mission that begins in the rain, and a jump far away */
        ps2_cloud_fly(&far, &sky, map, noise, p, sun, 0);
        CHECK(far.shower == 1 && far.wet == 1 && far.lens == 1 && far.mist == 0 && far.rain == 0, "dry at the start in the rain: %.2f %.2f %.2f", far.shower, far.wet, far.lens);
        ps2_cloud_glass(&far, &cam, craft, sun, &g);
        CHECK(g.rain[3] == 0, "rain from nowhere");
        p[0] += 60000; far.falls = 0;
        ps2_cloud_fly(&far, &sky, map, noise, p, sun, 0.1);
        CHECK(far.shower == 0 && far.wet == 0 && far.lens == 0, "wet from the rain 60 km away");
    }
    {   /* the sheet of clouds and the snow showers of mission 13 */
        static const float sun[3] = { 0, 0, 1 };
        const int n = PS2_CLOUD_MAP >> 3;
        const u8 *swells = map + 2 * (512 * 512 + 256 * 256 + 128 * 128);
        double most = 0, sum = 0, p[3];
        int hard = 0, dry = 0, places = 0;
        for (int i = 0; i < 256 * 256; i++) game[i] = 255;
        ps2_cloud_map(game, swell, more, 0, 0, map);
        sky = (ps2_cloud_layer){ .any = 1, .middle = 1477, .high = 380, .low = 177, .wide = 2651, .flat = 1, .showers = 1, .age = 10 };
        for (int y = -40000; y < 40000; y += 1600) for (int x = -40000; x < 40000; x += 1600) {
            ps2_cloud_flight fly = { .snow = 1 }, over = { .snow = 1 }, later = { .snow = 1 }, above = { .snow = 1 };
            ps2_cloud_layer then = sky;
            const double at[3] = { x, y, 1000 }, top[3] = { x, y, 1477 + 381 }, high[3] = { x, y, 2451 }, blown[3] = { x + 9.0 * 20, y + 4.0 * 20, 1000 };
            then.age += 20;
            ps2_cloud_fly(&fly, &sky, map, noise, at, sun, 1);
            ps2_cloud_fly(&over, &sky, map, noise, top, sun, 1);
            ps2_cloud_fly(&above, &sky, map, noise, high, sun, 1);
            ps2_cloud_fly(&later, &then, map, noise, blown, sun, 1);
            CHECK(fly.flakes >= 0 && fly.flakes <= 1 && fly.wet == 0 && fly.lens == 0, "at %d, %d it snows %.2f, and things get wet", x, y, fly.flakes);
            CHECK(over.inside == 0 && above.flakes == 0, "at %d, %d a tower stands over the sheet, or it snows from beyond the sky", x, y);
            sum += fabs(later.flakes - fly.flakes);                     /* the billows in it stay behind, so it is not quite the same */
            hard += fly.flakes > 0.5f;
            dry += fly.flakes < 0.05f;
            places++;
        }
        CHECK(hard > 0.1 * places && hard < 0.3 * places && dry > 0.5 * places, "it snows hard at %d of %d places, and hardly at %d", hard, places, dry);
        CHECK(sum / places < 0.05, "20 seconds later the showers are not where the wind took them: %.2f", sum / places);
        for (int i = 0; i < 40; i++) {                                  /* the first ten seconds, up the ravine, are clear */
            ps2_cloud_flight fly = { .snow = 1 };
            sky.age = i / 4.0;
            p[0] = 3557; p[1] = -25258 + 200 * sky.age; p[2] = 1220;
            ps2_cloud_fly(&fly, &sky, map, noise, p, sun, 1);
            most = fmax(most, fly.flakes);
        }
        CHECK(most < 0.05, "mission 13 begins in a shower: %.2f", most);
        sky.age = 5;
        for (int far = 0; far < 2; far++) {                             /* and so is the way ahead, up to showers 5 km on */
            double mean = 0;
            for (int i = 0; i < 60; i++) {
                ps2_cloud_flight fly = { .snow = 1 };
                p[0] = 3557; p[1] = -25258 + (far ? 5000 + 100 * i : 75 * i); p[2] = 1000;
                ps2_cloud_fly(&fly, &sky, map, noise, p, sun, 1);
                mean += fly.flakes / 60;
            }
            CHECK(far ? mean > 0.15 : mean < 0.05, "at the start of mission 13 it snows %.2f %s", mean, far ? "farther on" : "right ahead");
        }
        sky.age = 77;
        srand(5);
        for (int i = 0; i < 400; i++) {                                 /* the shader finds the same from what it is told, wherever the camera is and looks */
            const double from[3] = { rand() % 90000 - 45000, rand() % 90000 - 45000, rand() % 2400 }, to[3] = { rand() % 12000 - 6000, rand() % 12000 - 6000, (rand() % 2400) - from[2] };
            ps2_cloud_flight fly = { .snow = 1 };
            double x, y, a, b, much = 0, billow = 0, q[3], is;
            int c[2], e[2];
            matrix(m, from, 0.1 * i, 0.3 * sin(i), 0.2);
            ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam);
            CHECK(ps2_cloud_view(&sky, &cam, 512, 448, &u) == 0, "a camera in the snow does not see it");
            x = (u.snow[0] + 1.3 * u.map[2] * (to[0] + 0.45 * to[2])) * n - 0.5;
            y = (u.snow[1] + 1.3 * u.map[2] * (-to[1] - 0.22 * to[2])) * n - 0.5;
            a = x - floor(x); b = y - floor(y);
            c[0] = (int)floor(x) & (n - 1); e[0] = (c[0] + 1) & (n - 1); c[1] = (int)floor(y) & (n - 1); e[1] = (c[1] + 1) & (n - 1);
            for (int k = 0; k < 4; k++) much += (k & 1 ? a : 1 - a) * (k & 2 ? b : 1 - b) * swells[2 * ((k & 2 ? e[1] : c[1]) * n + (k & 1 ? e[0] : c[0])) + 1] / 255.0;
            for (int k = 0; k < 3; k++) q[k] = (k < 2 ? u.from[k] + to[k] * u.layer[3] : (u.snow[2] + to[2]) / 5200) * PS2_CLOUD_NOISE - 0.5;
            for (int k = 0; k < 8; k++) {
                int w[3];
                double part = 1;
                for (int j = 0; j < 3; j++) { const int up = k >> j & 1; const double f = q[j] - floor(q[j]); part *= up ? f : 1 - f; w[j] = ((int)floor(q[j]) + up) & (PS2_CLOUD_NOISE - 1); }
                billow += part * noise[4 * ((w[2] * PS2_CLOUD_NOISE + w[1]) * PS2_CLOUD_NOISE + w[0])] / 255.0;
            }
            is = fmin(fmax((much + 0.35 * (billow - 0.5) - 0.45) / 0.35, 0), 1);
            is *= is * (3 - 2 * is);
            for (int k = 0; k < 3; k++) p[k] = from[k] + to[k];
            if (p[2] > 2200) { const double f = (p[2] - 2200) / 250; is *= 1 - f * f * (3 - 2 * f); }
            ps2_cloud_fly(&fly, &sky, map, noise, p, sun, 1);
            CHECK(fabs(fly.flakes - is) < 0.02, "at %.0f, %.0f, %.0f m it snows %.3f, and in the picture %.3f", p[0], p[1], p[2], fly.flakes, is);
            CHECK(fabs(u.snow[2] - from[2]) < 0.01, "the picture has the snow %.0f m up", u.snow[2]);
        }
        for (int i = 0; i < 3; i++) {                                   /* from above it is seen looking down, and nothing of it looking up */
            const double from[3] = { 0, 0, 3000 };
            matrix(m, from, 1, i == 0 ? -0.6 : i == 1 ? 0 : 0.9, 0);
            ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam);
            CHECK((ps2_cloud_view(&sky, &cam, 512, 448, &u) >= 0) == (i < 2), "from above, look %d: the snow is %sseen", i, i < 2 ? "not " : "");
        }
    }
    if (wrong) { printf("%d things wrong\n", wrong); return 1; }
    printf("clouds: seen in %d of 3600 pictures, dry and light around the one flown through; map and noise repeat without a seam\n", seen);
    return 0;
}
