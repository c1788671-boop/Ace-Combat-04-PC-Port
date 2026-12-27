/* Checks the clouds with volume (ps2_cloud.c) on a made-up flight: the camera read from
   a matrix, clouds that stay put while the picture turns, a cloud the game fades out as
   the player flies into it, a jump to another place, the noise, and the sea as the game's
   camera sees it. */
#include "ps2_cloud.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CLOUDS = 14 };
static int wrong;
#define CHECK(x, ...) do { if (!(x)) { if (wrong++ < 10) { printf(__VA_ARGS__); putchar('\n'); } } } while (0)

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

static u32 draw(ps2_cloud_card *out, const ps2_cloud_camera *cam, double (*cloud)[4]) {
    u32 n = 0;
    for (int k = 0; k < CLOUDS; k++) {
        double v[3], x = 0, y = 0, z = 0, full;
        for (int i = 0; i < 3; i++) {
            v[i] = cloud[k][i] - cam->at[i];
            x += v[i] * cam->right[i];
        }
        for (int i = 0; i < 3; i++) { y += v[i] * cam->down[i]; z += v[i] * cam->ahead[i]; }
        if (z < 60) continue;
        ps2_cloud_card c = { (float)(cam->cx + cam->fx * x / z), (float)(cam->cy + cam->fy * y / z),
                             (float)(cam->fx * cloud[k][3] / z), (float)(cam->fy * 0.75 * cloud[k][3] / z),
                             (float)(2.0 * (cam->depth[0] / (z * 4.92) - cam->depth[1])), 0 };
        if (c.x + c.rx < 0 || c.x - c.rx > 512 || c.y + c.ry < 0 || c.y - c.ry > 448) continue;
        full = 90.0 * fmin(fmax((z / cloud[k][3] - 0.8) / 0.6, 0), 1);      /* gone before the player is there */
        if (full < 1) continue;
        c.alpha = (float)full;
        out[n++] = c;
    }
    return n;
}

int main(void) {
    static ps2_cloud_sky sky;
    static ps2_cloud_uniform u;
    static double cloud[CLOUDS][4];
    ps2_cloud_camera cam;
    ps2_cloud_card cards[64];
    float m[16] = {0}, seed[CLOUDS];
    double at[3] = { 300, -9000, 2000 };
    int inside = 0, known = 0;
    CHECK(!ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam), "zeros taken for a camera");
    m[0] = m[5] = m[10] = m[15] = 1;
    CHECK(!ps2_cloud_game_camera(m, 1, 1, 512, 448, &cam), "a menu's matrix taken for a camera");
    m[6] = NAN;
    CHECK(!ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam), "not a number taken for a camera");
    srand(4);
    for (int k = 0; k < CLOUDS; k++) {
        cloud[k][0] = rand() % 16000 - 8000;
        cloud[k][1] = rand() % 14000 - 4000;
        cloud[k][2] = 2500 + rand() % 1500;
        cloud[k][3] = 1500 + 130 * k;
        seed[k] = -1;
    }
    cloud[0][0] = 300; cloud[0][1] = 0; cloud[0][2] = 2300;             /* right in the way */
    for (int f = 0; f < 3600; f++) {
        double roll = 1.4 * sin(f / 170.0), yaw = 0.5 * sin(f / 400.0), pitch = 0.25 * sin(f / 230.0);
        at[1] += 4;
        matrix(m, at, yaw, pitch, roll);
        CHECK(ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam), "camera refused in frame %d", f);
        cam.depth[0] = 5.7131; cam.depth[1] = 8.65e-5;
        CHECK(fabs(cam.at[0] - at[0]) + fabs(cam.at[1] - at[1]) + fabs(cam.at[2] - at[2]) < 0.1, "camera in the wrong place");
        ps2_cloud_follow(&sky, &cam, cards, draw(cards, &cam, cloud), 512, 448);
        u32 n = ps2_cloud_view(&sky, &cam, 512, 448, &u);
        for (u32 i = 1; i < n; i++)
            CHECK(hypot(hypot(u.place[i][0], u.place[i][1]), u.place[i][2]) + 0.01
                  >= hypot(hypot(u.place[i - 1][0], u.place[i - 1][1]), u.place[i - 1][2]), "clouds out of order");
        for (int i = 0; i < PS2_CLOUD_KNOWN; i++) {
            const ps2_cloud *c = &sky.cloud[i];
            int k = 0;
            if (!c->used) continue;
            for (int j = 1; j < CLOUDS; j++)
                if (fabs(cloud[j][3] - c->radius[0]) < fabs(cloud[k][3] - c->radius[0])) k = j;
            double off = hypot(hypot(c->at[0] - cloud[k][0], c->at[1] - cloud[k][1]), c->at[2] - cloud[k][2]);
            CHECK(off < 12 && fabs(c->radius[0] / cloud[k][3] - 1) < 0.01, "frame %d: cloud %d is %.0f m away from its place", f, k, off);
            if (seed[k] < 0) { seed[k] = c->seed; known++; }
            CHECK(seed[k] == c->seed, "frame %d: cloud %d changed its look", f, k);
        }
        if (fabs(at[1] - cloud[0][1]) < 300) {      /* flying through it: the game draws no card any more */
            int there = 0;
            for (u32 i = 0; i < n; i++) there |= fabs(u.size[i][0] - cloud[0][3]) < 20 && u.size[i][2] > 0.6f;
            CHECK(there, "frame %d: the cloud around the player is gone", f);
            inside++;
        }
    }
    CHECK(known == CLOUDS || known >= 10, "only %d clouds seen", known);
    CHECK(inside > 100, "never inside a cloud");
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
    at[0] += 60000;
    matrix(m, at, 0, 0, 0);
    ps2_cloud_game_camera(m, 342.8f, 533.2f, 512, 448, &cam);
    ps2_cloud_follow(&sky, &cam, cards, 0, 512, 448);
    CHECK(ps2_cloud_view(&sky, &cam, 512, 448, &u) == 0, "clouds of the last place kept after a jump");

    {   static u8 noise[4 * PS2_CLOUD_NOISE * PS2_CLOUD_NOISE * PS2_CLOUD_NOISE];
        const int n = PS2_CLOUD_NOISE;
        ps2_cloud_noise(noise);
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
    {   static u8 noise[4 * PS2_CLOUD_NOISE * PS2_CLOUD_NOISE * PS2_CLOUD_NOISE];
        static const float sun[3] = { 0, 0, 1 };
        const double craft[3][3] = { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } };      /* level, to the north */
        ps2_cloud_flight fly = {0}, under = {0};
        ps2_glass_uniform g, look;
        double wettest = 0, before = -1, darkest = 1, p[3] = { 0, -4000, 3000 }, low[3] = { 0, 0, 500 };
        double landed = 0, soaked = 0, dry = 0, bare = 0;
        int edge = 0, deep = 0, after = 0;
        float last, lens = 0;
        ps2_cloud_noise(noise);
        memset(&sky, 0, sizeof sky);
        sky.cloud[0].used = 1;
        sky.cloud[0].at[2] = 3000;
        sky.cloud[0].radius[0] = 2800; sky.cloud[0].radius[1] = 2100;
        sky.cloud[0].solid = sky.cloud[0].shown = 0.8f;
        for (int f = 0; f <= 60 * 40; f++) {
            float was = fly.wet, lit = fly.light;
            p[1] = -4000 + 200.0 * f / 60;                                  /* 200 m a second */
            ps2_cloud_fly(&fly, &sky, noise, p, sun, 100 + f / 60.0);
            if (p[1] < -2000) CHECK(fly.wet == 0 && fly.inside == 0, "wet before the cloud, at %.0f m", p[1]);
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
        CHECK(fabs(fly.speed - 200) < 2 && fabs(fly.way[1] - 1) < 1e-6, "speed %.0f", fly.speed);
        CHECK(landed && landed < soaked - 40, "drops land at %.0f m, the glass is wet at %.0f m", landed, soaked);
        CHECK(lens > 0 && after > 100, "no drops on the lens");
        CHECK(bare && dry && bare < dry, "specks are gone at %.0f m, the glass is dry at %.0f m", bare, dry);
        CHECK(fabs(fly.run - 40) < 0.5, "in 40 seconds the water ran for %.2f", fly.run);
        {   /* the same way through a cloud of snow: as dense and as dark, and nothing gets wet */
            ps2_cloud_flight snow = { .snow = 1 };
            double most = 0, dim = 1;
            for (int f = 0; f <= 60 * 40; f++) {
                p[1] = -4000 + 200.0 * f / 60;
                ps2_cloud_fly(&snow, &sky, noise, p, sun, 100 + f / 60.0);
                CHECK(snow.wet == 0 && snow.rain == 0 && snow.lens == 0, "water from snow at %.0f m: %.2f %.2f %.2f", p[1], snow.wet, snow.rain, snow.lens);
                most = fmax(most, snow.inside);
                dim = fmin(dim, snow.light);
            }
            CHECK(most > 0.5 && dim == darkest, "a cloud of snow is thinner (%.2f) or lighter (%.2f, not %.2f)", most, dim, darkest);
            /* and glass that was wet before dries in it */
            snow.wet = snow.rain = snow.lens = 1.0f;
            for (int f = 0; f <= 60 * 5; f++) {
                p[1] = -500 + 200.0 * f / 60;
                ps2_cloud_fly(&snow, &sky, noise, p, sun, 200 + f / 60.0);
            }
            CHECK(snow.wet == 0 && snow.rain < 0.01 && snow.lens == 0, "still wet after 5 seconds in snow: %.2f %.2f %.2f", snow.wet, snow.rain, snow.lens);
            p[1] = 4000;
        }
        for (int fast = 0; fast < 2; fast++) {      /* the same pace at three times the speed, a quarter of it when hardly moving */
            double q[3] = { 0, 20000, 3000 };
            for (int f = 0; f <= 60 * 10; f++) {
                q[1] = 20000 + (fast ? 600.0 : 30.0) * f / 60;
                if (f == 60 * 4) before = under.run;
                ps2_cloud_fly(&under, &sky, noise, q, sun, 1000 * (fast + 1) + f / 60.0);
            }
            CHECK(fabs(under.run - before - (fast ? 6.0 : 1.5)) < 0.1, "at %d m/s the water ran %.2f in 6 seconds", fast ? 600 : 30, under.run - before);
        }
        memset(&under, 0, sizeof under);
        ps2_cloud_fly(&under, &sky, noise, low, sun, 0);
        CHECK(under.light < 0.2 && under.inside == 0, "no shadow under the cloud: %.2f", under.light);
        low[0] = 5000;
        ps2_cloud_fly(&under, &sky, noise, low, sun, 0.1);
        CHECK(under.light > 0.99, "shadow beside the cloud: %.2f", under.light);
        last = fly.wet = 0.5f;
        before = fly.run;
        ps2_cloud_fly(&fly, &sky, noise, p, sun, fly.seconds);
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
    if (wrong) { printf("%d things wrong\n", wrong); return 1; }
    printf("clouds: %d followed over 3600 frames, %d of them inside one; noise repeats without a seam\n", known, inside);
    return 0;
}
