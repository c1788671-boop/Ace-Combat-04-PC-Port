/* Checks the light on the whole scene (ps2_light.c) on made-up land and skies: sun and shade on slopes and behind a mountain,
   the light already painted into the ground, the sizes of that map, the sun and the shadows of the clouds as a camera
   sees them, and what day and night make of clouds, water, aircraft and the finished picture. */
#include "ps2_light.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIDE PS2_LAND_PLACES
#define APART (1024 / 4.92)     /* metres */
static int wrong;
#define CHECK(x, ...) do { if (!(x)) { if (wrong++ < 10) { printf(__VA_ARGS__); putchar('\n'); } } } while (0)

static float high[SIDE * SIDE], bright[SIDE * SIDE];
static u8 map[PS2_LIGHT_BYTES];
static u32 seed = 1;
static double rnd(void) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0; }
static double grey(const float *c) { return 0.2126 * c[0] + 0.7152 * c[1] + 0.0722 * c[2]; }
static double sun_at(int x, int z) { return map[2 * (z * SIDE + x)] / 127.5; }
static double sky_at(int x, int z) { return map[2 * (z * SIDE + x) + 1] / 255.0; }

/* Flat land around a round mountain in the middle, `up` metres high and `wide` places to each side. */
static void mountain(double up, double wide) {
    for (int z = 0; z < SIDE; z++) for (int x = 0; x < SIDE; x++) {
        high[z * SIDE + x] = (float)(up * fmax(1 - hypot(x - SIDE / 2, z - SIDE / 2) / wide, 0));
        bright[z * SIDE + x] = 0.3f;
    }
}

static ps2_light_scene day(void) {
    ps2_light_scene s = { .way = { 0.6f, 0.48f, 0.64f }, .sun = { 1, 1, 0.95f }, .second = { 0.2f, 0.25f, 0.3f }, .all = { 0.25f, 0.25f, 0.27f },
                          .horizon = { 0.55f, 0.65f, 0.8f }, .high = { 0.2f, 0.3f, 0.5f }, .sky = 1, .land = 0.3f };
    return s;
}
static ps2_light_scene night(void) {
    ps2_light_scene s = day();
    for (int k = 0; k < 3; k++) s.sun[k] = 0;
    return s;
}

static ps2_cloud_camera camera(double x, double y, double z, double yaw, double pitch, double roll) {
    ps2_cloud_camera c = { .ok = 1, .at = { x, y, z }, .fx = 342.8, .fy = 533.2, .cx = 256.5, .cy = 224.5 };
    double side[3] = { cos(yaw), -sin(yaw), 0 }, under[3] = { sin(yaw) * sin(pitch), cos(yaw) * sin(pitch), -cos(pitch) };
    c.ahead[0] = sin(yaw) * cos(pitch); c.ahead[1] = cos(yaw) * cos(pitch); c.ahead[2] = sin(pitch);
    for (int k = 0; k < 3; k++) {
        c.right[k] = cos(roll) * side[k] + sin(roll) * under[k];
        c.down[k] = cos(roll) * under[k] - sin(roll) * side[k];
    }
    return c;
}

int main(void) {
    const float east[3] = { 0.8f, 0, 0.6f }, low[3] = { 0.9682f, 0, 0.25f };
    ps2_light_scene s = day(), dark = night();
    ps2_light_uniform u;
    ps2_cloud_layer layer = { .any = 1, .shades = 1, .middle = 3000, .high = 770, .low = 240, .wide = 3600, .moved = { 1234, -777 } };
    static ps2_cloud_uniform clouds;
    double plain, painted;
    const int m = SIDE / 2;

    /* a mountain with a slope of 1 in 2, the sun in the east */
    mountain(20 * APART * 0.5, 20);
    ps2_light_land(high, bright, east, map);
    CHECK(fabs(sun_at(50, 50) - 1) < 0.01 && sky_at(50, 50) == 1, "flat ground gets %.2f of the sun and sees %.2f of the sky", sun_at(50, 50), sky_at(50, 50));
    CHECK(sun_at(m + 10, m) > 1.3 && sun_at(m - 10, m) < 0.5, "the sides of a mountain get %.2f and %.2f", sun_at(m + 10, m), sun_at(m - 10, m));
    CHECK(sky_at(m + 19, m) < 0.99 && sky_at(m, m) == 1, "its foot sees %.2f of the sky, its top %.2f", sky_at(m + 19, m), sky_at(m, m));
    plain = sun_at(m + 10, m) - sun_at(m - 10, m);
    /* a low sun: a long shadow lies on the flat ground beyond, but only there */
    ps2_light_land(high, bright, low, map);
    CHECK(sun_at(m - 22, m) < 0.1 && fabs(sun_at(m + 24, m) - 1) < 0.01 && fabs(sun_at(m - 24, m + 60) - 1) < 0.01, "behind it: %.2f, before it: %.2f, beside it: %.2f",
          sun_at(m - 22, m), sun_at(m + 24, m), sun_at(m - 24, m + 60));
    CHECK(fabs(sun_at(m - 90, m) - 1) < 0.01, "its shadow has no end");
    /* pictures of the ground that have the same light in them already */
    for (int z = 1; z < SIDE - 1; z++) for (int x = 1; x < SIDE - 1; x++)
        bright[z * SIDE + x] = (float)(0.3 * (1 - (high[z * SIDE + x + 1] - high[z * SIDE + x - 1]) / (2 * APART)));
    ps2_light_land(high, bright, east, map);
    painted = sun_at(m + 10, m) - sun_at(m - 10, m);
    CHECK(painted < 0.3 * plain && painted > 0, "%.2f of the light is added to pictures that have it, %.2f to others", painted, plain);
    /* each size is the mean of the one before */
    for (int size = SIDE / 2, at = SIDE * SIDE, of = 0; size > 0; of = at, at += size * size, size /= 2)
        for (int i = 0; i < size * size; i += 7) for (int k = 0; k < 2; k++) {
            const u8 *p = map + 2 * (of + (i / size * 2 * size + i % size) * 2) + k;
            CHECK(map[2 * (at + i) + k] == (p[0] + p[2] + p[4 * size] + p[4 * size + 2] + 2) / 4, "a size of %d is not the mean of the one before", size);
        }
    /* how bright the land is; water does not count */
    for (int i = 0; i < SIDE * SIDE; i++) bright[i] = i % 4 ? -1 : 0.4f;
    CHECK(fabsf(ps2_light_bright(bright) - 0.4f) < 1e-3f, "the land's brightness is %.3f", ps2_light_bright(bright));
    for (int i = 0; i < SIDE * SIDE; i++) bright[i] = i % 1000 ? -1 : 0.4f;
    CHECK(ps2_light_bright(bright) == 0, "a few rocks pass for land");

    for (int turn = 0; turn < 500; turn++) {
        ps2_cloud_camera cam = camera(40000 * (rnd() - 0.5), 40000 * (rnd() - 0.5), 4000 * rnd(), 6.28 * rnd(), 3 * (rnd() - 0.5), 6 * (rnd() - 0.5));
        double p[3] = { 9000 * (rnd() - 0.5), 9000 * (rnd() - 0.5), -cam.at[2] }, there[2], uv[2], rise;
        ps2_light_view(&s, &cam, &layer, &u);
        ps2_cloud_view(&layer, &cam, 512, 448, &clouds);
        for (int k = 0; k < 3; k++) {       /* from the picture's axes back to the world's */
            const float *axis = k == 0 ? u.east : k == 1 ? u.north : u.up;
            CHECK(fabs(u.to[0] * axis[0] + u.to[1] * axis[1] + u.to[2] * axis[2] - s.way[k]) < 1e-4, "the sun is somewhere else");
        }
        CHECK(fabs(u.east[3] - (cam.at[0] / APART + m + 0.5) / SIDE) < 1e-6 && fabs(u.north[3] - (cam.at[1] / APART + m + 0.5) / SIDE) < 1e-6, "the camera is somewhere else on the land");
        CHECK(fabsf(u.cast[0] - clouds.map[0]) < 1e-5f && fabsf(u.cast[1] - clouds.map[1]) < 1e-5f && fabsf(u.cast[2] / clouds.map[2] - 1) < 1e-4f, "or below the clouds");
        /* as in sea.glsl: which part of the clouds stands between the sun and a place at sea */
        rise = u.slant[2] - p[2];
        for (int k = 0; k < 2; k++) there[k] = p[k] + rise * s.way[k] / s.way[2];
        uv[0] = u.cast[0] + (p[0] + u.slant[0] * rise) * u.cast[2];
        uv[1] = u.cast[1] - (p[1] + u.slant[1] * rise) * u.cast[2];
        CHECK(fabs(rise - layer.middle) < 0.01, "the clouds are %.0f m above the sea", rise);
        CHECK(fabs(uv[0] - clouds.map[0] - there[0] * clouds.map[2]) < 1e-5 && fabs(uv[1] - clouds.map[1] + there[1] * clouds.map[2]) < 1e-5, "the shadow of another cloud");
    }
    CHECK(fabs(grey(u.sunny) + grey(u.shady) - 1) < 1e-4, "sun and sky give %.3f", grey(u.sunny) + grey(u.shady));
    CHECK(u.sunny[0] / u.sunny[2] > 1.1 * u.shady[0] / u.shady[2], "the shade is as warm as the sun");
    CHECK(u.cast[3] > 0.8f && u.to[3] == 1 && u.sunny[3] >= 1 && u.glow[3] > 0.9f && u.tone[0] > 0.3f, "there is no daylight");
    CHECK(u.white[0] == 1 && u.white[1] == 1 && u.white[2] == 1, "a blue sky is taken for a wrong white");
    {   const ps2_cloud_camera cam = camera(0, 0, 500, 1, 0, 0);
        ps2_light_scene green = day();
        float a[3] = { 1, 1, 1 }, b[3] = { 0.1f, 0.1f, 0.1f }, lit[3] = { 0.8f, 0.8f, 0.9f }, shade[3] = { 0, 0, 0 };
        ps2_light_view(&s, &cam, NULL, &u);
        CHECK(u.cast[3] == 0, "a shadow without clouds");
        {   ps2_cloud_layer only = layer;               /* where the game draws shadows and no clouds, they are soft and weaker */
            ps2_light_uniform soft;
            only.any = 0;
            ps2_light_view(&s, &cam, &layer, &u);
            ps2_light_view(&s, &cam, &only, &soft);
            CHECK(soft.to[3] == 0 && fabsf(soft.cast[3] / u.cast[3] - 0.5556f) < 1e-3f, "shadows of clouds that are not drawn hold back %.2f, others %.2f", soft.cast[3], u.cast[3]);
        }
        ps2_light_view(&dark, &cam, &layer, &u);
        CHECK(u.glow[3] == 0 && u.tone[0] == 0 && u.sunny[3] == 1 && grey(u.sunny) == 0 && u.cast[3] < 0.4f, "the sun shines at night");
        green.horizon[0] = green.horizon[2] = 0.6f; green.horizon[1] = 0.75f; green.high[0] = green.high[2] = 0.4f; green.high[1] = 0.5f;
        ps2_light_view(&green, &cam, &layer, &u);
        CHECK(u.white[1] < 1 && u.white[0] > 1 && u.white[2] > 1, "a green sky stays green");
        ps2_light_clouds(&dark, lit, shade);
        CHECK(lit[0] == 0.8f && lit[2] == 0.9f && shade[0] == 0, "clouds are lit at night");
        ps2_light_clouds(&s, lit, shade);
        CHECK(grey(shade) > 0.25 * grey(lit) && shade[2] > shade[0] && lit[0] <= 1 && lit[2] <= 1, "a cloud's dark side is %.2f, its bright side %.2f", grey(shade), grey(lit));
        for (int k = 0; k < 3; k++) {                   /* clouds of ice: white by day, pale at night, golden when the sun is; never brighter than white */
            ps2_light_scene now = k == 0 ? s : dark;
            if (k == 1) now.sun[0] = now.sun[1] = now.sun[2] = 0.27f;
            if (k == 2) { now = s; now.sun[0] = 1.3f; now.sun[1] = 1.0f; now.sun[2] = 0.7f; }
            ps2_light_ice(&now, lit, shade);
            CHECK(k == 1 ? grey(lit) > 0.2 && grey(lit) < 0.5 : grey(lit) > 0.7 && lit[0] <= 0.951f && lit[1] <= 0.951f && lit[2] <= 0.951f, "clouds of ice are %.2f bright", grey(lit));
            CHECK(k < 2 || lit[0] > 1.2f * lit[2], "they do not take on the sun's colour");
        }
        {   /* clouds that close the sky: the game has painted such a day dim already, so they take no more light away.  Few clouds change nothing */
            ps2_light_scene grey_day = day();
            ps2_light_uniform open, now;
            float last = -1, was[3] = {0};
            for (int k = 0; k < 3; k++) { grey_day.sun[k] = 0.55f; grey_day.horizon[k] = 0.5f; grey_day.high[k] = 0.6f; }
            ps2_light_view(&grey_day, &cam, &layer, &open);
            CHECK(open.shady[3] == 0, "a sky without a briefing is closed");
            for (int percent = 0; percent <= 100; percent += 5) {
                grey_day.cover = percent / 100.0f;
                ps2_light_view(&grey_day, &cam, &layer, &now);
                CHECK(now.shady[3] == ps2_light_closed(&grey_day) && now.shady[3] >= last && (percent > 50 || now.shady[3] == 0) && (percent < 100 || now.shady[3] == 1), "%d %% of clouds close the sky by %.2f", percent, now.shady[3]);
                CHECK(grey(now.sunny) + grey(now.shady) < 1.3, "where %d %% of clouds break it is dazzling: %.2f", percent, grey(now.sunny) + grey(now.shady));
                last = now.shady[3];
                if (percent <= 50) CHECK(!memcmp(&open, &now, sizeof now), "%d %% of clouds change the light", percent);
            }
            CHECK(fabs(grey(now.sunny) * (1 - now.cast[3]) + grey(now.shady) - 1) < 0.15 && grey(open.sunny) * (1 - open.cast[3]) + grey(open.shady) < 0.75, "below closed clouds the ground is lit by %.2f, else by %.2f",
                  grey(now.sunny) * (1 - now.cast[3]) + grey(now.shady), grey(open.sunny) * (1 - open.cast[3]) + grey(open.shady));
            ps2_light_view(&grey_day, &cam, NULL, &now);
            CHECK(now.shady[3] == 0, "clouds that throw no shadow close the sky");
            for (int turn = 0; turn < 2; turn++) {
                float sun_[3] = { 0.6f, 0.6f, 0.6f }, above[3] = { 0.3f, 0.3f, 0.3f }, below[3] = { 0.2f, 0.2f, 0.2f };
                grey_day.cover = (float)turn;
                ps2_light_craft(&grey_day, sun_, above, below);
                if (turn) CHECK(sun_[0] == was[0] && above[0] > 1.15f * was[1] && below[0] > 1.05f * was[2], "below closed clouds an aircraft gets %.2f from above and %.2f from below, not more than %.2f and %.2f", above[0], below[0], was[1], was[2]);
                was[0] = sun_[0]; was[1] = above[0]; was[2] = below[0];
            }
            for (int k = 0; k < 3; k++) { lit[k] = 0.62f; shade[k] = 0.4f; }
            CHECK(fabs(ps2_light_through(&grey_day, lit, shade) - 0.28) < 0.02, "%.2f comes through", ps2_light_through(&grey_day, lit, shade));       /* 0.4 + (0.4 + it) * 0.22 is 0.55 */
            grey_day.cover = 0.5f;
            CHECK(ps2_light_through(&grey_day, lit, shade) == 0, "light comes through a broken sky");
        }
        ps2_light_craft(&dark, a, b, b);
        CHECK(a[0] == 1 && b[0] == 0.1f, "aircraft are lit at night");
        ps2_light_craft(&s, a, b, b);
        CHECK(a[0] < 1 && b[0] > 0.1f, "aircraft have no softer shade by day");
    }
    {   float blue[3] = { 0.1f, 0.2f, 0.3f }, mud[3] = { 0.3f, 0.28f, 0.2f }, was = (float)grey(blue);
        ps2_light_water(&s, mud);
        CHECK(mud[0] == 0.3f && mud[2] == 0.2f, "mud has turned into sea");
        ps2_light_water(&s, blue);
        CHECK(blue[0] < 0.1f && blue[0] > 0 && blue[2] > 0.3f && fabs(grey(blue) / was - 1) < 0.15, "the sea is %.2f %.2f %.2f", blue[0], blue[1], blue[2]);
    }
    if (wrong) { printf("%d faults in the light\n", wrong); return 1; }
    puts("light: slopes, shadows of mountains and clouds, day and night are right");
    return 0;
}
