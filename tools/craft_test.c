/* Checks the light on aircraft (ps2_craft.c) on made-up bodies whose surface directions are
   known: a ball, a box, a thin plate seen from behind, the game's own directions, the
   shadow map, and odd input.  Triangles come in any winding, as in the game's strips. */
#include "ps2_craft.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int wrong;
#define CHECK(x, ...) do { if (!(x)) { if (wrong++ < 10) { printf(__VA_ARGS__); putchar('\n'); } } } while (0)
#define N PS2_CRAFT_TRIS
static ps2_craft_vec corner[3 * N], truth[3 * N], view[3 * N], normal[3 * N], place[3 * N];
static u8 casts[N];
static u32 tris;
static ps2_cloud_camera cam;

static float dot(ps2_craft_vec a, ps2_craft_vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

/* p in the camera's axes to what the game stores */
static ps2_craft_vec store(ps2_craft_vec p) {
    return (ps2_craft_vec){ (float)(cam.cx + cam.fx * p.x / p.z), (float)(cam.cy + cam.fy * p.y / p.z),
                            (float)(cam.depth[0] / p.z - cam.depth[1]) };
}

static void add(const ps2_craft_vec *p, const ps2_craft_vec *n) {
    int back = rand() & 1;
    for (int k = 0; k < 3; k++) {
        int from = back ? 2 - k : k;
        corner[3 * tris + k] = store(p[from]);
        truth[3 * tris + k] = n[from];
    }
    tris++;
}

static void ball(ps2_craft_vec at, float r, int rows, int cols) {
    for (int i = 0; i < rows; i++) for (int j = 0; j < cols; j++) {
        ps2_craft_vec p[4], n[4];
        for (int k = 0; k < 4; k++) {
            double a = M_PI * (i + (k >> 1)) / rows, b = 2 * M_PI * ((j + (k & 1)) % cols) / cols;
            n[k] = (ps2_craft_vec){ (float)(sin(a) * cos(b)), (float)cos(a), (float)(sin(a) * sin(b)) };
            if (i + (k >> 1) == 0 || i + (k >> 1) == rows) n[k] = (ps2_craft_vec){ 0, i ? -1 : 1, 0 };
            p[k] = (ps2_craft_vec){ at.x + r * n[k].x, at.y + r * n[k].y, at.z + r * n[k].z };
        }
        if (i) add((ps2_craft_vec[]){ p[0], p[1], p[2] }, (ps2_craft_vec[]){ n[0], n[1], n[2] });
        if (i < rows - 1) add((ps2_craft_vec[]){ p[2], p[1], p[3] }, (ps2_craft_vec[]){ n[2], n[1], n[3] });
    }
}

static void box(ps2_craft_vec at, float r) {
    for (int f = 0; f < 6; f++) {
        ps2_craft_vec p[4], n[4];
        for (int k = 0; k < 4; k++) {
            float v[3], d[3] = {0};
            d[f / 2] = f & 1 ? 1.0f : -1.0f;
            v[f / 2] = d[f / 2];
            v[(f / 2 + 1) % 3] = k & 1 ? 1.0f : -1.0f;
            v[(f / 2 + 2) % 3] = k & 2 ? 1.0f : -1.0f;
            n[k] = (ps2_craft_vec){ d[0], d[1], d[2] };
            p[k] = (ps2_craft_vec){ at.x + r * v[0], at.y + r * v[1], at.z + r * v[2] };
        }
        add((ps2_craft_vec[]){ p[0], p[1], p[2] }, n);
        add((ps2_craft_vec[]){ p[2], p[1], p[3] }, n);
    }
}

/* the greatest angle to the true direction, over the triangles whose outside is seen */
static double worst(u32 from, u32 to) {
    double w = 0;
    for (u32 t = from; t < to; t++) {
        int seen = 1;
        for (int k = 0; k < 3; k++) seen &= dot(truth[3 * t + k], view[3 * t + k]) < 0;
        for (int k = 0; k < 3 && seen; k++)
            w = fmax(w, acos(fmin(1, dot(truth[3 * t + k], normal[3 * t + k]))) * 180 / M_PI);
    }
    return w;
}

int main(void) {
    ps2_craft_uniform u;
    double a, b, exact = 0;
    u32 first, n, left = 0;
    srand(7);
    memset(&cam, 0, sizeof cam);
    cam.depth[0] = 5.7131; cam.depth[1] = 8.65e-5;
    cam.fx = 342.76; cam.fy = 533.18; cam.cx = 256; cam.cy = 224;
    {   /* a camera turned every way: right, down, ahead in east, north, up */
        double y = 0.7, p = -0.3, r = 0.5;
        double ahead[3] = { sin(y) * cos(p), cos(y) * cos(p), sin(p) }, side[3] = { cos(y), -sin(y), 0 };
        double under[3] = { sin(y) * sin(p), cos(y) * sin(p), -cos(p) };
        for (int i = 0; i < 3; i++) {
            cam.ahead[i] = ahead[i];
            cam.right[i] = cos(r) * side[i] + sin(r) * under[i];
            cam.down[i] = cos(r) * under[i] - sin(r) * side[i];
        }
    }

    ball((ps2_craft_vec){ 5, -3, 90 }, 20, 16, 32);
    first = tris;
    box((ps2_craft_vec){ -40, 20, 130 }, 10);
    ps2_craft_normals(&cam, corner, tris, view, normal);
    a = worst(0, first);
    b = worst(first, tris);
    CHECK(a < 6, "ball: a direction is %.1f degrees off", a);
    CHECK(b < 0.5, "box: a direction is %.1f degrees off, its edges were rounded", b);
    for (u32 i = 0; i < 3 * tris; i++) {
        float len = dot(normal[i], normal[i]);
        CHECK(len > 0.98f && len < 1.02f, "a direction of length %.3f", sqrtf(len));
    }

    /* the game's own directions, on the outside and on the inside of the same ball */
    for (u32 i = 0; i < 3 * first; i++) {
        ps2_craft_vec was = normal[i], t = truth[i];
        float e = (float)(t.x * cam.right[0] + t.y * cam.down[0] + t.z * cam.ahead[0]);
        float o = (float)(t.x * cam.right[1] + t.y * cam.down[1] + t.z * cam.ahead[1]);
        float seen = dot(t, was) < 0 ? -1.0f : 1.0f;
        ps2_craft_shine(&cam, 0.5f + 0.5f * e, 0.5f - 0.5f * o, &normal[i]);
        if (fabsf(dot(t, was)) > 0.97f && fabs(t.x * cam.right[2] + t.y * cam.down[2] + t.z * cam.ahead[2]) > 0.2)
            exact = fmax(exact, 1 - seen * dot(t, normal[i]));
        else left++;
        CHECK(dot(was, normal[i]) > 0.49f, "the game's direction turned a corner over");
    }
    CHECK(exact < 1e-4, "the game's direction is lost: %.5f", exact);
    CHECK(left < first, "too few corners compared");
    {
        ps2_craft_vec v = { 0, 0, -1 }, was = v;
        ps2_craft_shine(&cam, NAN, 0.5f, &v);
        ps2_craft_shine(&cam, 7.0f, 0.5f, &v);
        CHECK(!memcmp(&v, &was, sizeof v), "nonsense taken for a direction");
    }

    /* the box throws its shadow away from the sun; what is far off throws none */
    ball((ps2_craft_vec){ 100, 0, 1200 }, 20, 6, 8);
    ps2_craft_normals(&cam, corner, tris, view, normal);
    memset(&u, 0, sizeof u);
    u.sun[0] = 0.48f; u.sun[1] = -0.6f; u.sun[2] = -0.64f;
    u.up[0] = (float)cam.right[2]; u.up[1] = (float)cam.down[2]; u.up[2] = (float)cam.ahead[2];
    memset(casts, 1, sizeof casts);
    n = ps2_craft_shadow(view, tris, casts, place, &u);
    CHECK(n == first + 12, "%u triangles throw a shadow, not %u", n, first + 12);
    CHECK(u.up[3] == 1.0f && u.sun[3] > 0, "no shadow map");
    for (u32 i = 0; i < 3 * n; i++)
        CHECK(place[i].x > 0 && place[i].x < 1 && place[i].y > 0 && place[i].y < 1 && place[i].z > 0 && place[i].z < 1,
              "a corner is outside the shadow map");
    {   ps2_craft_vec p = view[0], q = { p.x + 5 * u.sun[0], p.y + 5 * u.sun[1], p.z + 5 * u.sun[2] };
        float d[3];
        for (int c = 0; c < 3; c++) d[c] = u.map[c][0] * (q.x - p.x) + u.map[c][1] * (q.y - p.y) + u.map[c][2] * (q.z - p.z);
        CHECK(fabsf(d[0]) < 1e-4f && fabsf(d[1]) < 1e-4f && d[2] > 0.001f, "the map does not look along the sun");
    }
    memset(casts, 0, sizeof casts);
    CHECK(ps2_craft_shadow(view, tris, casts, place, &u) == 0 && u.up[3] == 0.0f, "a shadow of nothing");

    /* more than fits, all in one point, and triangles without an area */
    memset(corner, 0, sizeof corner);
    for (u32 i = 0; i < 3 * N; i++) corner[i].z = 0.05f;
    ps2_craft_normals(&cam, corner, N + 5, view, normal);
    for (u32 i = 0; i < 3 * N; i++) {
        corner[i].x = (float)(rand() % 512); corner[i].y = (float)(rand() % 448); corner[i].z = 0.001f + 1e-5f * (float)(rand() % 5000);
    }
    ps2_craft_normals(&cam, corner, N, view, normal);
    for (u32 i = 0; i < 3 * N; i++) CHECK(isfinite(normal[i].x + normal[i].y + normal[i].z), "not a number among the directions");

    if (wrong) { printf("%d things wrong\n", wrong); return 1; }
    printf("aircraft: ball within %.1f degrees, box within %.2f, the game's own directions kept, shadows of %u triangles\n", a, b, n);
    return 0;
}
