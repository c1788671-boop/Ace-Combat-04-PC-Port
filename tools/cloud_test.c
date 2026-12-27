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
    {   /* where it rains, by the game's own rule: made-up weather in its memory */
        u8 *ram = calloc(1, 32u << 20);
        const u32 clouds = 0x20F33100u, cover = 0x01200000u, drift = 0x00E00000u, bad = 0x01FFFF00u;
        const float high = 2000.0f * 4.92f, none = 0.0f, moved[2] = { 4096.0f, -2048.0f };
        const double cell = 2048.0 / 4.92, wide = 256 * cell;
        double p[3] = { 700, -900, 500 }, q[3];
        if (!ram) return 1;
        CHECK(ps2_cloud_game_rain(NULL, p) == 0, "rain without a game");
        memset(ram + 64, 255, 65536);           /* what lies where no pointer should lead */
        for (int map = 0; map < 36; map++) {
            const int patches = map == 1 || map == 31, everywhere = map == 8 || map == 28;
            memset(ram + 0x4104D0, 0, 0x20);
            ram[0x29F377] = (u8)map;
            CHECK(ps2_cloud_game_rain(ram, p) == 0, "map %d: rain without clouds", map);
            memcpy(ram + 0x4104D4, &bad, 4);
            CHECK(ps2_cloud_game_rain(ram, p) == 0, "map %d: rain from beyond the memory", map);
            memcpy(ram + 0x4104D4, &clouds, 4);
            memcpy(ram + 0xF33100 + 0xC4, &none, 4);
            CHECK(ps2_cloud_game_rain(ram, p) == 0, "map %d: rain from clouds on the ground", map);
            memcpy(ram + 0xF33100 + 0xC4, &high, 4);
            CHECK(ps2_cloud_game_rain(ram, p) == everywhere, "map %d: it rains %.2f without a map of the clouds", map, ps2_cloud_game_rain(ram, p));
            memcpy(ram + 0x4104EC, &cover, 4);
            memcpy(ram + 0x4104D0, &drift, 4);
            memset(ram + drift + 0x20, 0, 12);
            memset(ram + cover, 255, 65536);
            for (int k = 0; k <= 24; k++) {                             /* it ends a little below the clouds */
                double want = fmin(fmax((1.0 - k / 20.0) / (everywhere ? 0.2 : 0.1), 0), 1);
                p[2] = 100.0 * k;
                CHECK(fabs(ps2_cloud_game_rain(ram, p) - (patches || everywhere ? want : 0)) < 1e-6, "map %d: at %.0f m it rains %.2f", map, p[2], ps2_cloud_game_rain(ram, p));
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
                    CHECK(fabs(ps2_cloud_game_rain(ram, q) - off[i][2]) < 1e-3, "map %d: %.0f, %.0f m east and north it rains %.2f, not %.2f", map, q[0], q[1], ps2_cloud_game_rain(ram, q), off[i][2]);
                }
            }
            q[0] = NAN;
            CHECK(ps2_cloud_game_rain(ram, q) == 0, "rain nowhere");
        }
        free(ram);
    }
    {   /* from dry air into rain, up into the cloud above, down again and out; 60 pictures a second */
        static u8 noise[4 * PS2_CLOUD_NOISE * PS2_CLOUD_NOISE * PS2_CLOUD_NOISE];
        static const float sun[3] = { 0, 0, 1 };
        static const double craft[3][3] = { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } };
        ps2_cloud_flight fly = {0}, snow = { .snow = 1 }, far = {0};
        ps2_glass_uniform g;
        double p[3] = { 0, 0, 1000 }, was[3] = {0}, through = 0, spray = 0;
        ps2_cloud_noise(noise);
        memset(&sky, 0, sizeof sky);
        sky.cloud[0].used = 1;
        sky.cloud[0].at[1] = 4000; sky.cloud[0].at[2] = 3000;
        sky.cloud[0].radius[0] = 2800; sky.cloud[0].radius[1] = 2100;
        sky.cloud[0].solid = sky.cloud[0].shown = 0.8f;
        for (int f = 0; f <= 60 * 40; f++) {
            const double t = f / 60.0;
            const float wet = fly.wet, lens = fly.lens, shower = fly.shower;
            if (f) p[1] += 200.0 / 60;
            p[2] = t > 15 && t < 25 ? 3000 : 1000;                      /* a jump this small is still the same flight */
            if (t > 15 && t < 25) p[1] = 4000 + 200.0 * (t - 20);
            snow.falls = fly.falls = t > 5 && t < 30 && p[2] < 2000;
            fly.held = t > 12 && t < 13;
            if (f && fabs(p[2] - was[2]) > 1) { fly.at[1] = p[1] - 200.0 / 60; fly.at[2] = snow.at[2] = p[2]; snow.at[1] = fly.at[1]; }
            ps2_cloud_fly(&fly, &sky, noise, p, sun, 100 + t);
            ps2_cloud_fly(&snow, &sky, noise, p, sun, 100 + t);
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
        ps2_cloud_fly(&far, &sky, noise, p, sun, 0);
        CHECK(far.shower == 1 && far.wet == 1 && far.lens == 1 && far.mist == 0 && far.rain == 0, "dry at the start in the rain: %.2f %.2f %.2f", far.shower, far.wet, far.lens);
        ps2_cloud_glass(&far, &cam, craft, sun, &g);
        CHECK(g.rain[3] == 0, "rain from nowhere");
        p[0] += 60000; far.falls = 0;
        ps2_cloud_fly(&far, &sky, noise, p, sun, 0.1);
        CHECK(far.shower == 0 && far.wet == 0 && far.lens == 0, "wet from the rain 60 km away");
    }
    if (wrong) { printf("%d things wrong\n", wrong); return 1; }
    printf("clouds: %d followed over 3600 frames, %d of them inside one; noise repeats without a seam\n", known, inside);
    return 0;
}
