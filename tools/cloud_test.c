/* Checks the clouds with volume (ps2_cloud.c) on a made-up flight: the camera read from
   a matrix, clouds that stay put while the picture turns, a cloud the game fades out as
   the player flies into it, a jump to another place, and the noise. */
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
    if (wrong) { printf("%d things wrong\n", wrong); return 1; }
    printf("clouds: %d followed over 3600 frames, %d of them inside one; noise repeats without a seam\n", known, inside);
    return 0;
}
