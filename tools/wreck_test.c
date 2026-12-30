/* Checks how aircraft are torn apart (ps2_wreck.c, ps2_model.c) on a made-up game memory and a made-up
   aircraft: what is read of the game's objects and of its clock in a flight, a pause, a new try and a replay;
   that a wreck begins and ends when it should, hides the game's own model, stands still in a pause and
   repeats itself; that nothing overflows when many fall at once; how large its fireball gets and that it burns
   out; when oil gets onto the lens; what flies up where a wreck comes down, in the sea and on land, and when that is
   heard; that sparks fly ahead of the fire there, and what they are right before the camera; that a second camera sees the
   same wrecks and changes nothing; and which of the game's own explosions and columns of smoke are left out (ps2_hle_wreck.c). */
#include "../runtime/src/ps2_hle_wreck.c"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int wrong;
#define CHECK(x, ...) do { if (!(x)) { if (wrong++ < 12) { printf("line %d: ", __LINE__); printf(__VA_ARGS__); putchar('\n'); } } } while (0)
#define UNITS 4.92

/* ---- what the port provides ---- */

u8 *ps2_pt[PS2_PT_ENTRIES], *ps2_ram;
u32 ps2_watch_addr, ps2_watch_last;
ps2_settings ps2_cfg;
void ps2_watch_hit(u32 a, u64 v, int w) { (void)a; (void)v; (void)w; }
u8 ps2_mmio_r8(u32 a) { (void)a; wrong++; return 0; }
u16 ps2_mmio_r16(u32 a) { (void)a; wrong++; return 0; }
u32 ps2_mmio_r32(u32 a) { (void)a; wrong++; return 0; }
u64 ps2_mmio_r64(u32 a) { (void)a; wrong++; return 0; }
void ps2_mmio_w8(u32 a, u8 v) { (void)a; (void)v; wrong++; }
void ps2_mmio_w16(u32 a, u16 v) { (void)a; (void)v; wrong++; }
void ps2_mmio_w32(u32 a, u32 v) { (void)a; (void)v; wrong++; }
void ps2_mmio_w64(u32 a, u64 v) { (void)a; (void)v; wrong++; }
void ps2_log(const char *f, ...) { (void)f; }
static struct { u32 fn; ps2_hook_fn run; int instead; } hooks[8];
static int nhooks;
static int hook(u32 fn, ps2_hook_fn run, int instead) { hooks[nhooks].fn = fn; hooks[nhooks].run = run; hooks[nhooks].instead = instead; return ++nhooks; }
int ps2_hook_before(u32 fn, ps2_hook_fn run, void *user, int p, const char *who) { (void)user; (void)p; (void)who; return hook(fn, run, 0); }
int ps2_hook_replace(u32 fn, ps2_hook_fn run, void *user, int p, const char *who) { (void)user; (void)p; (void)who; return hook(fn, run, 1); }

/* ---- the game's memory ---- */

enum { TABLE = 0x1218F40, MISSION = 0x500000, STATE = 0x510000, EFFECTS = 0x600000, BURSTS = EFFECTS + 0x30700, PIECES = EFFECTS + 0x31710 };
static u8 *ram;
static void word(u32 at, u32 v) { memcpy(ram + at, &v, 4); }
static void number(u32 at, float v) { memcpy(ram + at, &v, 4); }
static void phase(u16 v) { memcpy(ram + STATE + 0x0E, &v, 2); }
static void object(u32 slot, int hp, u8 type, u8 kind, const float at[9], u32 is, u32 how) {
    u8 *r = ram + TABLE + slot * 0xA0u;
    s16 h = (s16)hp;
    for (int k = 0; k < 9; k++) memcpy(r + k / 3 * 16 + k % 3 * 4, &at[k], 4);
    memcpy(r + 0x5E, &h, 2);
    memcpy(r + 0x4C, &is, 4);
    memcpy(r + 0x54, &how, 4);
    r[0x69] = type;
    r[0x6A] = kind;
}
#define CLOCK 0x4D15E0u
/* One of the game's explosions, so many steps old; age -1: it is over. */
static void explosion(u32 i, u32 kind, const float at[3], int age, u32 own) {
    const u32 r = BURSTS + i * 0x40u, bits = BURSTS + 0x1000u + 4u * (i / 32u);
    u32 there;
    word(0x4106B4, EFFECTS);
    memcpy(&there, ram + bits, 4);
    word(bits, age < 0 ? there & ~(1u << i % 32u) : there | 1u << i % 32u);
    for (u32 k = 0; k < 3; k++) number(r + 4 * k, at[k]);
    word(r + 0x20, (u32)age);
    word(r + 0x28, kind);
    word(r + 0x2C, own);
}

static float level[9] = { 4920, -9840, 492, 0, 0, 0, 0, 0, 16.4f };
static void go(int steps) {                         /* two of them fly on */
    level[2] += level[8] * (float)steps;
    for (int i = 0; i < 2; i++) memcpy(ram + TABLE + i * 0xA0 + 8, &level[2], 4);
}

static void reading(void) {
    static ps2_wreck_world w;
    static const float dive[9] = { 0, 0, 0, -0.5f, 1.2f, 0.7f, 1, 2, 3 };
    const u32 there = 0x01000000u, falls = 0x20000u;
    u32 scene, clock;
    int i, k;
    ram = calloc(1, 0x2000000);
    if (!ram) { puts("no memory"); exit(1); }
    ps2_wreck_read(ram, &w);
    CHECK(!w.count, "%u objects without a mission", w.count);
    word(0x2A1F70, TABLE);
    word(0x4104F4, MISSION);
    word(0x4104A8, STATE);
    phase(0x0B);
    word(CLOCK, 100);
    object(0, 95, 2, 0, level, there, 0);
    object(1, 45, 0x30, 1, level, there, 0);
    object(2, 45, 0x30, 1, dive, there, 0);
    object(3, 45, 7, 2, level, there, 0);           /* something on the ground */
    for (i = 4; i < 9; i++) object((u32)i, 45, 7, 1, level, 0, 0);      /* and some that are not there yet */
    ps2_wreck_read(ram, &w);
    CHECK(w.count == 9 && w.object[0].kind == 0 && w.object[1].kind == 1 && w.object[3].kind > 1, "%u objects", w.count);
    CHECK(fabs(w.object[1].at[0] - 1000) < 0.01 && fabs(w.object[1].at[1] - 100) < 0.01 && fabs(w.object[1].at[2] - 2000) < 0.01, "at %f %f %f", w.object[1].at[0], w.object[1].at[1], w.object[1].at[2]);
    CHECK(fabs(w.object[1].speed[1] - 200) < 0.01 && fabs(w.object[1].turn[2][1] - 1) < 1e-6 && fabs(w.object[1].turn[1][2] + 1) < 1e-6 && fabs(w.object[1].turn[0][0] - 1) < 1e-6, "it does not fly north");
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) {
        const float *a = w.object[2].turn[i], *b = w.object[2].turn[k];
        CHECK(fabs(a[0] * b[0] + a[1] * b[1] + a[2] * b[2] - (i == k)) < 1e-5, "axes %d and %d are not square", i, k);
    }
    CHECK(w.object[2].turn[2][2] < -0.4, "its nose is not down");
    scene = w.scene;
    clock = w.clock;
    for (i = 101; i < 111; i++) { word(CLOCK, (u32)i); go(1); ps2_wreck_read(ram, &w); }
    CHECK(w.scene == scene && w.clock == clock + 10, "after ten steps the clock is at %u", w.clock - clock);
    for (i = 0; i < 5; i++) ps2_wreck_read(ram, &w);            /* a pause */
    CHECK(w.scene == scene && w.clock == clock + 10, "it runs in a pause");
    {   /* read in the middle of a step: the clock is ahead of the aircraft, then behind them */
        static const int came[][3] = { { 1, 0, 0 }, { 1, 2, 2 }, { 2, 1, 3 }, { 0, 1, 4 }, { 1, 1, 5 }, { 0, 1, 6 }, { 2, 1, 7 }, { 1, 1, 8 } };
        clock = w.clock;
        for (i = 0, k = 110; i < 8; i++) {
            word(CLOCK, (u32)(k += came[i][0]));
            go(came[i][1]);
            ps2_wreck_read(ram, &w);
            CHECK(w.clock == clock + (u32)came[i][2], "the clock at %d, the aircraft %d steps on: %u instead of %d", k, came[i][1], w.clock - clock, came[i][2]);
        }
        for (i = 0; i < 20; i++) { word(CLOCK, (u32)++k); ps2_wreck_read(ram, &w); }       /* all stand still, but time goes on */
        CHECK(w.clock >= clock + 8 + 18 && w.clock <= clock + 8 + 20, "time stands still with the aircraft: %u", w.clock - clock);
        for (i = 0; i < 30; i++) { word(CLOCK, (u32)++k); go(1); ps2_wreck_read(ram, &w); }
        clock = w.clock;
        word(CLOCK, (u32)++k); ps2_wreck_read(ram, &w);         /* and after that it still tells who is ahead */
        CHECK(w.clock == clock, "the clock went on without the aircraft");
        word(CLOCK, (u32)++k); go(2); ps2_wreck_read(ram, &w);
        CHECK(w.clock == clock + 2, "%u steps instead of two", w.clock - clock);
    }
    {   /* the game's explosions: those of aircraft, as long as they are there */
        static const float nowhere[3] = { NAN, 0, 0 };
        u32 n = 0;
        explosion(0, 0xC1, level, 0, 8);
        explosion(1, 0x05, level, 0, 6);            /* on the ground */
        explosion(2, 0x81, nowhere, 0, 6);
        explosion(40, 0x83, dive, 0, 11);
        ps2_wreck_read(ram, &w);
        for (i = 0; i < PS2_WRECK_BURSTS; i++) n += w.burst[i].number != 0;
        CHECK(n == 2 && w.burst[0].number && w.burst[40].number && w.burst[0].number != w.burst[40].number, "%u explosions of aircraft", n);
        CHECK(fabs(w.burst[0].at[0] - 1000) < 0.01 && fabs(w.burst[0].at[1] - level[2] / UNITS) < 0.01 && fabs(w.burst[0].at[2] - 2000) < 0.01, "one at %f %f %f", w.burst[0].at[0], w.burst[0].at[1], w.burst[0].at[2]);
        CHECK(w.burst[40].size > w.burst[0].size && w.burst[0].size > 0, "sizes %f and %f", w.burst[0].size, w.burst[40].size);
        explosion(0, 0xC1, level, -1, 8);
        word(0x4106B4, 0x1FFFFFF0);
        ps2_wreck_read(ram, &w);
        CHECK(!w.burst[40].number, "explosions beyond the end of the memory");
        word(0x4106B4, EFFECTS);
        ps2_wreck_read(ram, &w);
        CHECK(!w.burst[0].number && w.burst[40].number, "one that is over is still there");
        explosion(40, 0x83, dive, -1, 11);
    }
    clock = w.clock;
    object(1, 0, 0x30, 1, level, there, falls);
    word(CLOCK, (u32)k + 3);
    go(3);
    ps2_wreck_read(ram, &w);
    CHECK(!w.object[1].hp && w.object[2].hp && w.clock == clock + 3, "nobody was shot down");
    word(CLOCK, 0);                                 /* a new try */
    object(1, 45, 0x30, 1, level, there, 0);
    ps2_wreck_read(ram, &w);
    CHECK(w.scene == scene + 1 && w.clock == clock + 3 && w.object[1].hp, "a new try is still scene %u, clock %u", w.scene - scene, w.clock - clock);
    /* the replay: hit points are what was left at the end */
    phase(0x11);
    word(CLOCK, 500);
    object(1, 0, 0x30, 1, level, there, 0);
    object(2, 0, 0x30, 1, dive, there, 0);
    ps2_wreck_read(ram, &w);
    CHECK(w.scene == scene + 2 && w.object[1].hp && w.object[2].hp, "in the replay they are dead from the start");
    object(1, 0, 0x30, 1, level, there, falls);     /* this one falls, the other is taken away; for one picture it only seems so */
    object(2, 0, 0x30, 1, dive, 0, 0);
    word(CLOCK, 501);
    ps2_wreck_read(ram, &w);
    CHECK(!w.object[1].hp && w.object[2].hp, "falling: %d, away for a picture: %d", w.object[1].hp, w.object[2].hp);
    object(2, 0, 0x30, 1, dive, there, 0);
    word(CLOCK, 502);
    ps2_wreck_read(ram, &w);
    object(2, 0, 0x30, 1, dive, 0, 0);
    for (i = 503; i < 506; i++) { word(CLOCK, (u32)i); ps2_wreck_read(ram, &w); CHECK(w.object[2].hp, "taken away too soon"); }
    word(CLOCK, 506);
    ps2_wreck_read(ram, &w);
    CHECK(!w.object[2].hp, "it was taken away and is still there");
    scene = w.scene;
    object(1, 0, 0x30, 1, level, there, 0);
    object(2, 0, 0x30, 1, dive, there, 0);
    word(CLOCK, 490);                               /* its next round */
    ps2_wreck_read(ram, &w);
    CHECK(w.scene == scene + 1 && w.object[1].hp && w.object[2].hp, "the next round of the replay is the same scene");
    object(1, 0, 0x30, 1, level, 0x30001300u, falls);       /* one that falls when a round begins, and one that is as the last round left it */
    object(2, 0, 0x30, 1, dive, 0x00001100u, falls);
    word(CLOCK, 480);
    ps2_wreck_read(ram, &w);
    CHECK(w.object[1].hp && !w.object[2].hp, "at its beginning one that falls has %d, one that lies there %d", w.object[1].hp, w.object[2].hp);
    word(CLOCK, 481);
    ps2_wreck_read(ram, &w);
    CHECK(w.object[1].hp, "a picture that misses one reading does not see it whole");
    for (i = 482; i < 490; i++) { word(CLOCK, (u32)i); ps2_wreck_read(ram, &w); }
    CHECK(!w.object[1].hp && !w.object[2].hp, "one that fell when the replay began stays whole");
    for (; i < 800; i++) { word(CLOCK, (u32)i); ps2_wreck_read(ram, &w); CHECK(!w.object[1].hp, "it gets whole again"); }
    number(TABLE + 2 * 0xA0, NAN);
    ps2_wreck_read(ram, &w);
    CHECK(w.object[2].kind > 1, "it takes a place that is no number");
    word(0x2A1F70, 0x1FFFFFF0);
    ps2_wreck_read(ram, &w);
    CHECK(!w.count, "a table at the end of the memory");
}

/* ---- the strips that VU1 gets ---- */

static ps2_model_list list;

static void noting(void) {
    static u32 mem[1024 * 4];
    float place[4][4] = { { 1 }, { 0, 1 }, { 0, 0, 1 }, { 100, 200, 300, 400 } };
    enum { TOP = 16 };
    u32 *at = mem + TOP * 4, i;
    memset(&list, 0, sizeof list);
    ps2_model_rec = &list;
    memcpy(at, place, sizeof place);
    at[22 * 4 + 1] = 0x300E0000u;                   /* three registers; textured, shaded strip */
    at[22 * 4 + 2] = 0x412u;
    at[23 * 4] = 5;
    for (i = 0; i < 5; i++) {
        u32 *q = at + (32 + 4 * i) * 4;
        float p[3] = { (float)i, 2, 3 };
        q[0] = 2048; q[1] = (u32)-4096;
        q[4] = 10; q[5] = 20; q[6] = 30; q[7] = 128;
        memcpy(q + 8, p, sizeof p);
        q[13] = (u32)-4096;
    }
    ps2_model_strip_begin((const u8 *)mem, sizeof mem, TOP);
    CHECK(ps2_model_now == 1 && list.models == 1 && list.strips == 1 && list.corners == 5, "%u models, %u strips, %u corners", list.models, list.strips, list.corners);
    CHECK(list.corner[3].at[0] == 3 && list.corner[3].s == 0.5f && list.corner[3].t == -1 && list.corner[3].normal[1] == -1 && list.corner[3].rgba[3] == 128, "a corner is not what it was");
    ps2_model_drawn(7, 30, 9);
    ps2_model_drawn(7, 39, 3);
    CHECK(list.strip[0].draw == 8 && list.ranges == 1 && list.range[0].count == 12, "it is in %u ranges of draw %u", list.ranges, list.strip[0].draw);
    ps2_model_strip_begin((const u8 *)mem, sizeof mem, TOP);
    CHECK(list.models == 1 && list.strips == 2 && list.model[0].count == 2, "the same place is another model");
    at[3 * 4] = 0;
    ps2_model_strip_begin((const u8 *)mem, sizeof mem, TOP);
    CHECK(list.models == 2, "another place is the same model");
    at[22 * 4 + 2] = 0x41;
    ps2_model_strip_begin((const u8 *)mem, sizeof mem, TOP);
    CHECK(!ps2_model_now && list.strips == 3, "something else counts as a strip");
    at[22 * 4 + 2] = 0x412u;
    at[23 * 4] = 81;
    ps2_model_strip_begin((const u8 *)mem, sizeof mem, TOP);
    ps2_model_strip_begin((const u8 *)mem, sizeof mem, 1000);
    CHECK(!ps2_model_now && list.strips == 3, "it reads beyond the memory of VU1");
    ps2_model_rec = NULL;
}

/* ---- a flight ---- */

enum { CRAFT = 14, PAINT = 5, MOST = 60000, PUFFS = 16384 };
static ps2_wreck_world world;
static ps2_cloud_camera cam;
static u32 shape_strips, shape_corners;         /* the same model for all of them */
static u8 hide[PS2_MODEL_MOST];
static ps2_wreck_corner corner[MOST];
static ps2_wreck_group group[64];
static ps2_wreck_uniform uniform;
static ps2_wreck_puff puff[PUFFS];
static u32 corners, groups, puffs, meetings;

static int paint(u32 draw) { return draw == 9 ? PAINT : -1; }
static int fresh(int p) { return p == PAINT; }

/* A plate between two corners of a grid, both sides, metres in the aircraft's axes. */
static void side(const double o[3], const double a[3], const double b[3], int na, int nb) {
    double n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] }, len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    for (int i = 0; i < na; i++) {
        ps2_model_strip *s = &list.strip[shape_strips++];
        s->first = shape_corners;
        s->count = 2u * (u32)nb + 2u;
        s->draw = 9;
        for (int j = 0; j <= nb; j++) for (int e = 0; e < 2; e++) {
            ps2_model_corner *c = &list.corner[shape_corners++];
            for (int k = 0; k < 3; k++) {
                c->at[k] = (float)((o[k] + a[k] * (i + e) / na + b[k] * j / nb) * UNITS);
                c->normal[k] = (float)(n[k] / len);
            }
            c->s = (float)(i + e) / (float)na;
            c->t = (float)j / (float)nb;
        }
    }
}
static void block(double x0, double x1, double y0, double y1, double z0, double z1, int nx, int ny, int nz) {
    const double o[3] = { x0, y0, z0 }, p[3] = { x1, y1, z1 }, x[3] = { x1 - x0, 0, 0 }, y[3] = { 0, y1 - y0, 0 }, z[3] = { 0, 0, z1 - z0 };
    const double nex[3] = { x0 - x1, 0, 0 }, ney[3] = { 0, y0 - y1, 0 }, nez[3] = { 0, 0, z0 - z1 };
    side(o, z, y, nz, ny); side(o, x, z, nx, nz); side(o, y, x, ny, nx);
    side(p, ney, nez, ny, nz); side(p, nez, nex, nz, nx); side(p, nex, ney, nx, ny);
}

/* What all of them look like: a fighter, or something so many times as large. */
static void craft(double g) {
    memset(&list, 0, sizeof list);
    shape_strips = shape_corners = 0;
    block(-0.8 * g, 0.8 * g, -0.8 * g, 0.8 * g, -7.5 * g, 7.5 * g, 2, 2, 16);
    block(0.8 * g, 5 * g, -0.1 * g, 0.1 * g, -3 * g, 1 * g, 8, 1, 6);
    block(-5 * g, -0.8 * g, -0.1 * g, 0.1 * g, -3 * g, 1 * g, 8, 1, 6);
    block(-0.06 * g, 0.06 * g, -3.4 * g, -0.8 * g, -7 * g, -4.4 * g, 1, 5, 5);
    block(0.8 * g, 2.8 * g, 0, 0.12 * g, -7.4 * g, -5.6 * g, 4, 1, 3);
    block(-2.8 * g, -0.8 * g, 0, 0.12 * g, -7.4 * g, -5.6 * g, 4, 1, 3);
    list.strips = shape_strips;
    list.corners = shape_corners;
}

/* The picture that the game draws of all that still fly. */
static void draw(void) {
    list.models = list.from;
    for (u32 i = 0; i < world.count; i++) {
        const ps2_wreck_object *o = &world.object[i];
        ps2_model *m = &list.model[list.models];
        double p[3], x = 0, y = 0, z = 0;
        if (o->kind > 1) continue;
        for (int k = 0; k < 3; k++) {
            p[k] = (o->at[k] - cam.at[k]) * UNITS;
            x += p[k] * cam.right[k]; y += p[k] * cam.down[k]; z += p[k] * cam.ahead[k];
            m->turn[k][0] = o->turn[k][0];          /* east, down, north */
            m->turn[k][1] = -o->turn[k][2];
            m->turn[k][2] = o->turn[k][1];
        }
        m->place[3][0] = (float)(x * cam.fx + (2048.0 + list.aside) * z);
        m->place[3][1] = (float)(y * cam.fy + 2048.0 * z);
        m->place[3][3] = (float)z;
        m->first = 0;
        m->count = shape_strips;
        list.models++;
    }
}

static void picture(int steps) {
    world.clock += (u32)steps;
    for (u32 i = 0; i < world.count; i++) if (world.object[i].kind <= 1) for (int k = 0; k < 3; k++) world.object[i].at[k] += world.object[i].speed[k] * steps / 60.0;
    draw();
    ps2_wreck_picture(&world, &list, &cam, paint, fresh, hide);
}

static u32 sum(const void *p, size_t n) { const u8 *b = p; u32 h = 2166136261u; while (n--) h = (h ^ *b++) * 16777619u; return h; }
static u32 look(void) {
    corners = ps2_wreck_solid(&cam, corner, MOST, group, &groups, &uniform);
    puffs = ps2_wreck_puffs(&cam, 900, puff, PUFFS);
    return sum(corner, corners * sizeof *corner) ^ sum(puff, puffs * sizeof *puff) * 3u ^ sum(&uniform, sizeof uniform) * 7u;
}
static int whole(const float *v, u32 n) { while (n--) if (!isfinite(*v++)) return 0; return 1; }
static int longer(const ps2_wreck_puff *p, double than) {
    const double x = p->b[0] - p->a[0], y = p->b[1] - p->a[1], z = p->b[2] - p->a[2];
    return x * x + y * y + z * z > than * than;
}
static void sound(const char *when) {       /* whatever happens, only numbers that mean something */
    u32 n = 0;
    double last = 1e30;
    CHECK(corners <= MOST && corners % 3 == 0 && puffs <= PUFFS && groups <= 32, "%s: %u corners, %u looks, %u puffs", when, corners, groups, puffs);
    CHECK(whole((const float *)&uniform, sizeof uniform / 4), "%s: the uniforms", when);
    for (u32 i = 0; i < groups; i++) { CHECK(group[i].first == n && group[i].paint == PAINT, "%s: look %u", when, i); n += group[i].count; }
    CHECK(n == corners, "%s: %u of %u corners have a look", when, n, corners);
    for (u32 i = 0; i < corners; i++) {
        const ps2_wreck_corner *c = &corner[i];
        CHECK(whole(c->at, 3) && whole(c->normal, 3) && isfinite(c->s) && isfinite(c->t) && c->at[2] > 0, "%s: corner %u", when, i);
        CHECK((c->code >> 6 & 63) <= PS2_WRECK_MOST * PS2_WRECK_CUTS && (c->code >> 20 & 7) <= PS2_WRECK_SHARD, "%s: code %08X", when, c->code);
    }
    for (u32 i = 0; i < puffs; i++) {
        const ps2_wreck_puff *p = &puff[i];
        const double far = p->kind == PS2_WRECK_SMOKE ? p->a[2] : 0.5 * (p->a[2] + p->b[2]);
        CHECK(whole(p->a, 3) && whole(p->b, 3) && isfinite(p->ra + p->rb + p->heat + p->solid + p->age) && p->ra >= 0 && p->kind <= PS2_WRECK_LIGHT, "%s: puff %u", when, i);
        if (p->kind != PS2_WRECK_STRAND) {      /* a link goes with the whole of its strand */
            CHECK(far < 0.05 || far <= last * 1.001 + 0.001, "%s: puff %u is %f away, the one before %f", when, i, far, last);
            last = far;
        } else if (i && p[-1].kind == PS2_WRECK_STRAND && !memcmp(p[-1].b, p->a, sizeof p->a) && longer(p, 1e-3) && longer(&p[-1], 1e-3)) {     /* one that has just begun has no length, and another may begin there */
            CHECK(p->ra == p[-1].rb && p->heat == p[-1].age && !memcmp(&p->solid, &p[-1].seed, 4), "%s: links %u and %u do not meet", when, i - 1, i);
            meetings++;
        }
    }
}

/* Whether two puffs run into one another: how far the lines in their middle are apart, and how thick they are. */
static int touch(const ps2_wreck_puff *p, const ps2_wreck_puff *q) {
    double best = 1e30;
    for (int i = -8; i <= 8; i++) for (int j = -8; j <= 8; j++) {
        double far = 0;
        for (int k = 0; k < 3; k++) {
            const double d = p->a[k] + p->b[k] * i / 8.0 - q->a[k] - q->b[k] * j / 8.0;
            far += d * d;
        }
        best = fmin(best, far);
    }
    return best < 0.36 * (p->ra + q->ra) * (p->ra + q->ra);
}

static void begin(int n) {              /* n aircraft fly north side by side, the camera follows 60 m behind the second */
    static const float level[3][3] = { { 1, 0, 0 }, { 0, 0, -1 }, { 0, 1, 0 } };
    const u32 scene = world.scene + 1u;
    memset(&world, 0, sizeof world);
    world.scene = scene;
    world.clock = 1000;
    world.count = (u32)n;
    for (int i = 0; i < n; i++) {
        ps2_wreck_object *o = &world.object[i];
        o->at[0] = 40.0 * (i - 1); o->at[1] = 0; o->at[2] = 1500;
        o->speed[1] = 220;
        memcpy(o->turn, level, sizeof level);
        o->hp = 45;
        o->type = 0x30;
        o->kind = i != 0;
    }
    cam = (ps2_cloud_camera){ .ok = 1, .right = { 1, 0, 0 }, .down = { 0, 0, -1 }, .ahead = { 0, 1, 0 }, .at = { 6, -60, 1508 }, .fx = 377, .fy = 586, .cx = 256.5, .cy = 224.5, .depth = { 5.7, 0 } };
}
static void follow(void) { cam.at[1] = world.object[0].at[1] - 60; }
static int surface_set;                 /* there is made-up ground, not the sea everywhere */

/* The fire of an explosion so many steps ago: how far from its middle it reaches, and how hot the hottest of it is. */
static float ball(const double at[3], u32 steps, float *hot, u32 *flames) {
    double d[3], m[3], far = 0;
    for (int k = 0; k < 3; k++) d[k] = at[k] - cam.at[k];
    m[0] = d[0] * cam.right[0] + d[1] * cam.right[1] + d[2] * cam.right[2];
    m[1] = d[0] * cam.down[0] + d[1] * cam.down[1] + d[2] * cam.down[2];
    m[2] = d[0] * cam.ahead[0] + d[1] * cam.ahead[1] + d[2] * cam.ahead[2];
    *hot = 0;
    *flames = 0;
    for (u32 i = 0; i < puffs; i++) {
        const ps2_wreck_puff *p = &puff[i];
        *flames += p->kind == PS2_WRECK_FLAME && p->heat == 2 && p->solid > 0.02f;
        if (p->kind != PS2_WRECK_SMOKE || p->seed >> 24 & 1 || fabs(p->age * 60 - steps) > 1.5 || p->heat < 0.05f) continue;
        *hot = fmaxf(*hot, p->heat);
        far = fmax(far, sqrt(pow(p->a[0] - m[0], 2) + pow(p->a[1] - m[1], 2) + pow(p->a[2] - m[2], 2)) + p->ra);
    }
    return (float)far;
}
static u32 closed(void) {               /* tears that are still to come */
    u32 n = 0;
    for (int i = 0; i < PS2_WRECK_CUTS; i++) n += uniform.cut[i][2][2] < 0;
    return n;
}
static void fly(int steps) { while (steps--) { picture(1); follow(); } }

static void explosions(void) {
    float hot, far;
    u32 flames, i, before;
    double at[3];
    begin(2);                                   /* beside one that hardly moves: large at once, burnt out after some seconds */
    world.object[1].speed[1] = 32;
    fly(30);
    cam = (ps2_cloud_camera){ .ok = 1, .right = { 0, 1, 0 }, .down = { 0, 0, -1 }, .ahead = { -1, 0, 0 }, .at = { world.object[1].at[0] + 300, world.object[1].at[1], 1500 },
                              .fx = 377, .fy = 586, .cx = 256.5, .cy = 224.5, .depth = { 5.7, 0 } };
    memcpy(at, world.object[1].at, sizeof at);
    world.object[1].hp = 0;
    for (i = 1; i <= 260; i++) {
        picture(1);
        look();
        far = ball(at, i, &hot, &flames);
        if (i == 3) CHECK(flames >= 12, "%u flames shoot out of it", flames);
        if (i == 14) CHECK(far > 14 && far < 40 && hot > 0.7f, "after %.2f s it reaches %.1f m and burns %.2f", i / 60.0, far, hot);
        if (i == 30) CHECK(!flames && hot > 0.6f, "after half a second there are %u of those flames, and it burns %.2f", flames, hot);
        if (i == 60) CHECK(hot > 0.3f, "after a second it burns only %.2f", hot);
        if (i == 150) CHECK(hot < 0.25f, "after %.1f s it still burns %.2f", i / 60.0, hot);
        sound("a fireball");
    }

    for (int run = 0; run < 4; run++) {         /* the game explodes there once more: 0 not at all, 1 too far away, 2 too soon, 3 at the wreck */
        begin(2);
        fly(30);
        world.object[1].hp = 0;
        fly(run == 2 ? 6 : 50);
        look();
        before = closed();
        if (run) {
            const double *m = world.object[1].at;
            world.burst[7].number = 77;
            world.burst[7].size = 1;
            for (int k = 0; k < 3; k++) world.burst[7].at[k] = m[k] + (k == 0 ? run == 1 ? 60 : 3 : 0);
        }
        picture(1);
        follow();
        look();
        ball(at, 1, &hot, &flames);
        CHECK(run == 3 ? flames >= 12 : run == 2 || !flames, "run %d: %u flames of a second explosion", run, flames);
        for (i = 0; i < 20; i++) { picture(1); follow(); }     /* it is told of again and again, but it is only one */
        look();
        flames = 0;
        for (i = 0; i < puffs; i++) flames += puff[i].kind == PS2_WRECK_LIGHT;
        CHECK(flames <= 1 + (run == 2), "run %d: %u of them", run, flames);
        fly(20);
        look();
        if (run == 3) CHECK(!closed(), "%u of %u tears are still closed after the second explosion", closed(), before);
        world.burst[7].number = 0;
    }

    begin(1);                                   /* a player's own: not seen from the seat, and no flames right at the eye */
    fly(30);
    world.object[0].hp = 0;
    before = 0;
    for (i = 0; i < 6; i++) {
        cam.at[0] = world.object[0].at[0]; cam.at[1] = world.object[0].at[1] + world.object[0].speed[1] / 60.0 + (i < 3 ? 0 : 5); cam.at[2] = i < 3 ? 1500 : 1501;
        picture(1);
        look();
        if (i >= 3) CHECK(ps2_wreck_count() == 1 && !corners, "from the seat %u corners of the own wreck are seen", corners);
        for (u32 j = 0; j < puffs; j++) if (puff[j].kind == PS2_WRECK_FLAME && puff[j].heat == 2) {
            const float *a = puff[j].a, *b = puff[j].b;
            const double d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, n = d[0] * d[0] + d[1] * d[1] + d[2] * d[2],
                         t = n > 0 ? fmin(fmax(-(a[0] * d[0] + a[1] * d[1] + a[2] * d[2]) / n, 0), 1) : 0;
            const double close = sqrt(pow(a[0] + d[0] * t, 2) + pow(a[1] + d[1] * t, 2) + pow(a[2] + d[2] * t, 2));
            if (close > 2.5) continue;
            before++;
            CHECK(puff[j].solid < 0.4f, "a flame %.1f m from the eye is %.2f solid", close, puff[j].solid);
        }
    }
    CHECK(before > 5, "only %u flames came close to the eye", before);
    cam.at[1] = world.object[0].at[1] - 60;
    picture(1);
    look();
    CHECK(corners > 300, "from outside only %u corners of it", corners);
}

/* Oil that runs from a wreck, seen from the side: from the whole of the aircraft and far behind it, torn into pieces, and none of it ahead of
   what it runs from: the first point of each link has left later than the second. */
static void streaks(void) {
    for (int run = 0; run < 4; run++) {
        const ps2_wreck_object *o = &world.object[1 + run];         /* no two of them break in the same way */
        double ahead = -1e9, behind = 1e9, link = 0, longest = 0, left = 1e9, right = -1e9, back = 0, all = 0;
        u32 many = 0;
        begin(2 + run);
        fly(30);
        cam = (ps2_cloud_camera){ .ok = 1, .right = { 0, 1, 0 }, .down = { 0, 0, -1 }, .ahead = { -1, 0, 0 }, .at = { o->at[0] + 120, o->at[1], 1500 },
                                  .fx = 377, .fy = 586, .cx = 256.5, .cy = 224.5, .depth = { 5.7, 0 } };
        world.object[1 + run].hp = 0;
        for (int i = 1; i <= 150; i++) {
            double whole_ = 0;
            cam.at[1] = o->at[1] + o->speed[1] / 60;
            picture(1);
            look();
            for (u32 j = 0; j < puffs; j++) {
                const ps2_wreck_puff *p = &puff[j];
                const int first = !j || p[-1].kind != PS2_WRECK_STRAND || memcmp(p[-1].b, p->a, sizeof p->a);
                const double far = sqrt(pow(p->b[0] - p->a[0], 2) + pow(p->b[1] - p->a[1], 2) + pow(p->b[2] - p->a[2], 2));
                if (p->kind != PS2_WRECK_STRAND) continue;
                ahead = fmax(ahead, p->a[0]);
                link = fmax(link, far);
                whole_ = (first ? 0 : whole_) + far;
                back += fmax(p->a[0] - p->b[0], 0);
                all += fabs(p->a[0] - p->b[0]);
                if (i != 45) continue;
                behind = fmin(behind, p->b[0]);
                longest = fmax(longest, whole_);
                if (first) many++, left = fmin(left, 120 - p->a[2]), right = fmax(right, 120 - p->a[2]);
            }
        }
        CHECK(ahead < 8.5, "run %d: oil is %.1f m ahead of the middle, the nose is at 7.5", run, ahead);
        CHECK(back > 0.99 * all, "run %d: %.1f %% of the oil runs ahead of its piece", run, 100 - 100 * back / all);
        CHECK(behind < -35, "run %d: oil only as far as %.1f m behind", run, -behind);
        CHECK(link < 6, "run %d: a strand jumps %.1f m to where it begins", run, link);
        CHECK(longest > 9 && longest < 32, "run %d: the longest strand has %.1f m in one piece", run, longest);
        CHECK(many >= 60 && right - left > 7, "run %d: %u pieces on %.1f m, the wings have 10", run, many, right - left);
    }
}

/* ---- the game's own explosions ---- */

static ps2_ctx regs;
static int called(u32 fn, u32 entry, u32 kind) {        /* the game calls one of its functions: 1 if it does not run */
    int r = 0;
    regs.r[4].ud[0] = entry;
    regs.r[8].ud[0] = kind;
    for (int i = 0; i < nhooks; i++) if (hooks[i].fn == fn) r |= hooks[i].run(&regs, NULL) && hooks[i].instead;
    return r;
}
static void tell(void) {                /* what flies, in the game's memory */
    for (u32 i = 0; i < world.count; i++) {
        const ps2_wreck_object *o = &world.object[i];
        const float at[9] = { (float)(o->at[0] * UNITS), (float)(-o->at[2] * UNITS), (float)(o->at[1] * UNITS), 0, 0, 0, 0, 0, (float)(o->speed[1] * UNITS / 60) };
        object(i, o->hp, o->type, o->kind, at, 0x01000000u, 0);
    }
}
/* It sets one off beside an aircraft, with two burning fragments, and shows it for some steps; bit n of the answer: left out in step n, bit n + 16: its fragments. */
static u32 shows(u32 i, u32 kind, int craft, float aside, int hp_after) {
    const u32 at = BURSTS + i * 0x40u, piece = PIECES + (2 * i + 1) * 0x1B0u;
    float p[3];
    u32 out = 0;
    for (int k = 0; k < 3; k++) memcpy(&p[k], ram + TABLE + craft * 0xA0 + 4 * k, 4);
    p[0] += aside * (float)UNITS;
    explosion(i, kind, p, 0, i + 5);
    CHECK(!called(0x1F09C8, at, kind) && !called(0x1F37E0, piece, 0), "the game does not get to fill its explosion");
    for (int step = 1; step < 6; step++) {
        const s16 hp = (s16)hp_after;
        explosion(i, kind, p, step, i + 5);
        if (step == 2 && hp_after >= 0) memcpy(ram + TABLE + craft * 0xA0 + 0x5E, &hp, 2);
        out |= (u32)called(0x1F13D0, at, 0) << step;
        out |= (u32)called(0x1F3D38, piece, 0) << (step + 16);
    }
    return out;
}

/* It adds to the smoke behind an aircraft: 1 if that is left out. */
static int smoke(u32 record) {
    int r;
    regs.r[2].ud[0] = 99;
    regs.r[5].ud[0] = record;
    r = called(0x18AC00, 7, 0);
    CHECK(regs.r[2].ud[0] == (r ? 7u : 99u), "the column of smoke is number %u from then on", regs.r[2].uw[0]);
    return r;
}
static int smoke_of(int craft) { return smoke(TABLE + (u32)craft * 0xA0u); }

/* Something falls into the water so many metres beside an aircraft: 1 if the game's splash is left out.  what: 4 for an aircraft. */
static int splash_at(u32 what, int craft, float aside) {
    const u32 place = 0x520000;
    for (u32 k = 0; k < 3; k++) { float v; memcpy(&v, ram + TABLE + (u32)craft * 0xA0u + 4 * k, 4); number(place + 4 * k, v + (k ? 0 : aside * (float)UNITS)); }
    regs.r[5].ud[0] = place;
    return called(0x196760, what, 0);
}
/* The ring of dust of an explosion there that the game is filling. */
static int ring_at(u32 kind, int craft, float aside, u32 from_where) {
    int r;
    splash_at(0, craft, aside);                 /* only for the place */
    called(0x1F09C8, BURSTS + 20 * 0x40, kind);
    regs.r[31].ud[0] = from_where;
    r = called(0x1FC6C0, 0x520000, 0);
    regs.r[31].ud[0] = 0;
    return r;
}

static void left_out(void) {
    const u32 always = 0x3E003Eu, never = 0;
    const float own[3] = { 0, 0, 0 };
    u32 r;
    for (u32 i = 0; i < 0x2000000u >> PS2_PAGE_BITS; i++) ps2_pt[i] = ram + (i << PS2_PAGE_BITS);
    ps2_ram = ram;
    ps2_hle_wreck_attach();
    CHECK(nhooks == 7, "%d hooks", nhooks);
    word(0x2A1F70, TABLE);
    phase(0x0B);
    ps2_cfg.scene_wrecks = 1;
    begin(4);
    for (int i = 0; i < 4; i++) world.object[i].at[0] = 200.0 * (i - 1);
    fly(30);
    tell();
    CHECK((r = shows(0, 0x81, 1, 8, 45)) == (1u << 1 | 1u << 17), "a hit that it survives: %08X", r);         /* one step passes until that is known */
    CHECK(!smoke_of(0) && !smoke_of(1), "smoke behind one that flies");
    CHECK((r = shows(1, 0x81, 1, 8, 0)) == always, "a hit that it does not survive: %08X", r);
    CHECK(smoke_of(1) && !smoke_of(2), "smoke behind one that breaks apart with the next picture");
    CHECK(!smoke(TABLE + 0xA4) && !smoke(TABLE + 160 * 0xA0) && !smoke(TABLE - 0xA0) && !smoke(0), "smoke behind something else");
    CHECK(smoke(0x20000000u + TABLE + 0xA0), "the same record by its other address");
    tell();
    CHECK((r = shows(2, 0xC1, 1, 8, 45)) >> 1 & 1, "it takes no step to tell");
    CHECK((r = shows(3, 0x45, 1, 0, 0)) == never, "one on the ground: %08X", r);
    tell();
    CHECK((r = shows(4, 0x80, 2, 90, 0)) == never, "one far from any aircraft: %08X", r);
    tell();
    world.object[2].hp = 0;
    tell();
    CHECK((r = shows(5, 0xC2, 2, 0, -1)) == always, "of one that is shot down by guns: %08X", r);
    fly(1);
    tell();
    CHECK(smoke_of(2) && !smoke_of(1), "smoke behind a wreck");
    world.object[2].hp = 45;                    /* another one in its place */
    tell();
    CHECK(!smoke_of(2), "smoke behind one that flies where a wreck was");
    world.object[2].hp = 0;
    tell();
    called(0x1F09C8, BURSTS + 5 * 0x40, 0x45);          /* its place is used for another one while its fragments still fly */
    CHECK(!called(0x1F13D0, BURSTS + 5 * 0x40, 0) && called(0x1F3D38, PIECES + 11 * 0x1B0, 0), "another explosion in the place of the last one");
    fly(1);
    tell();
    CHECK((r = shows(6, 0xC3, 2, 20, -1)) == always, "the next one at a wreck: %08X", r);
    CHECK((r = shows(13, 0xB5, 2, 4, -1)) == always && (r = shows(14, 0xB6, 2, 0, -1)) == always, "where it hits the ground: %08X", r);
    CHECK((r = shows(15, 0xB5, 2, 26, -1)) == never, "of something else on the ground there: %08X", r);
    CHECK((r = shows(16, 0xB4, 2, 0, -1)) == never && (r = shows(17, 0xF4, 2, 0, -1)) == never, "of a missile that hits the ground there: %08X", r);
    CHECK(splash_at(4, 2, 6) && !splash_at(4, 2, 26) && !splash_at(0, 2, 0) && !splash_at(5, 2, 0), "the splash of a wreck, of something beside it, of weapons");
    CHECK(splash_at(4, 1, 6) && splash_at(4, 1, 15), "the splash of one that flies into the water, also with its nose first");
    CHECK(ring_at(0xB5, 2, 6, 0x1F12C8) && ring_at(0xB6, 1, 0, 0x1F12C8), "the dust of a wreck, and of one that flies into the ground");
    CHECK(!ring_at(0xB5, 2, 26, 0x1F12C8) && !ring_at(0xB4, 2, 0, 0x1F12C8) && !ring_at(0xB5, 2, 0, 0x20C408), "the dust of something else there");
    ps2_cfg.scene_wrecks = 0;
    CHECK((r = shows(7, 0xC2, 2, 0, -1)) == never, "with the setting off: %08X", r);
    CHECK(!splash_at(4, 2, 0) && !ring_at(0xB5, 2, 0, 0x1F12C8), "splash and dust with the setting off");
    CHECK(!smoke_of(2), "smoke with the setting off");
    ps2_cfg.scene_wrecks = 1;
    world.object[3].speed[1] = 5;               /* parked: nothing breaks there */
    world.object[3].at[2] = 3;
    fly(90);
    tell();
    CHECK((r = shows(8, 0xC1, 3, 0, 0)) == never, "of a parked one: %08X", r);
    CHECK(!smoke_of(3) && !splash_at(4, 3, 0), "smoke behind a parked one");
    phase(0x10);                                /* the replay: all hit points are what they were at the end */
    for (int i = 0; i < 2; i++) word(TABLE + (u32)i * 0xA0u + 0x5Cu, 0);
    CHECK(!smoke_of(0) && !smoke_of(1), "smoke in the replay behind one that still flies");
    CHECK((r = shows(18, 0xB6, 1, 6, -1)) == always, "where it hits the ground in the replay, some steps before it is taken away: %08X", r);
    for (int i = 0; i < 2; i++) word(TABLE + (u32)i * 0xA0u + 0x54u, 0x20000u);
    CHECK(smoke_of(0) && smoke_of(1), "smoke in the replay behind one that falls");
    phase(0x0B);

    begin(3);                                   /* the camera has not seen what they look like: only a player's own is known to break apart */
    for (int i = 0; i < 3; i++) world.object[i].type = 0x55, world.object[i].at[0] = 200.0 * (i - 1);
    for (int i = 0; i < 10; i++) { world.clock++; list.models = 0; ps2_wreck_picture(&world, &list, &cam, paint, fresh, hide); }
    tell();
    CHECK((r = shows(9, 0xC1, 1, 0, 0)) == never, "of one that nobody has seen: %08X", r);
    CHECK(!smoke_of(1), "smoke behind one that nobody has seen");
    world.object[0].hp = 0;
    tell();
    CHECK((r = shows(10, 0xC1, 0, 0, -1)) == always, "of the player's own: %08X", r);
    CHECK(smoke_of(0), "smoke behind the player's own");
    ps2_wreck_reset();
    CHECK(!ps2_wreck_takes(ram, own, 0) && !smoke_of(0), "a wreck of the last flight");
    word(0x4104F4, 0);
    CHECK((r = shows(11, 0xC1, 0, 0, -1)) == never, "without a mission: %08X", r);
    CHECK(!smoke_of(0), "smoke without a mission");
}

/* The game may let one fall for longer than a wreck lasts, and more of them at one time than there are wrecks. */
static void long_fall(void) {
    const int many = PS2_WRECK_MOST + 1;
    u32 r;
    word(0x4104F4, MISSION);
    phase(0x0B);
    begin(3);
    fly(30);
    world.object[1].hp = 0;
    fly(50 * 60);
    tell();
    CHECK(ps2_wreck_count() == 1 && !hide[0] && hide[1] && !hide[2], "it falls for 50 s: %u wrecks, hidden %d %d %d", ps2_wreck_count(), hide[0], hide[1], hide[2]);
    CHECK(smoke_of(1), "smoke after 50 s");
    world.object[1].kind = 0xFF;                /* the game takes it away: it falls on by itself */
    fly(20 * 60);
    CHECK(ps2_wreck_count() == 1, "its wreck is gone before it is down");
    fly(40 * 60);
    CHECK(!ps2_wreck_count(), "its wreck stays for good");

    begin(many + 2);
    for (int i = 0; i < many + 2; i++) world.object[i].at[0] = 200.0 * (i - 1);
    fly(30);
    for (int i = 1; i <= many; i++) { world.object[i].hp = 0; fly(2); }
    tell();
    CHECK(ps2_wreck_count() == PS2_WRECK_MOST, "%u wrecks", ps2_wreck_count());
    for (int i = 0; i < many + 2; i++) CHECK(hide[i] == (i >= 1 && i <= many) && smoke_of(i) == hide[i], "of %d that fall number %d is hidden: %d", many, i, hide[i]);
    CHECK((r = shows(12, 0xC1, 1, 0, -1)) == 0, "an explosion where no wreck is left: %08X", r);
    world.object[1].hp = 45;                    /* another one in its place */
    fly(1);
    CHECK(!hide[1], "one that flies where a wreck was is hidden");
    begin(many + 2);
    fly(30);
    for (int i = 1; i <= many; i++) { world.object[i].hp = 0; fly(2); }
    world.object[1].type ^= 1;                  /* or one that never had any hit points */
    fly(1);
    CHECK(!hide[1] && hide[2], "another kind of aircraft where a wreck was is hidden");
}

/* ---- its trail of smoke ---- */

/* The camera looks at a place, from there and so far away. */
static void look_at(const double at[3], double x, double y, double z) {
    const double far = sqrt(x * x + y * y + z * z), flat = sqrt(x * x + y * y);
    cam.at[0] = at[0] + x; cam.at[1] = at[1] + y; cam.at[2] = at[2] + z;
    cam.ahead[0] = -x / far; cam.ahead[1] = -y / far; cam.ahead[2] = -z / far;
    cam.right[0] = -y / flat; cam.right[1] = x / flat; cam.right[2] = 0;
    cam.down[0] = x * z / far / flat; cam.down[1] = y * z / far / flat; cam.down[2] = -flat / far;
}
/* The game lets one fall for so many steps. */
static void sink(int craft, int steps) {
    while (steps--) {
        double *v = world.object[craft].speed;
        for (int k = 0; k < 2; k++) v[k] *= 0.9939;
        v[2] = fmax(v[2] - 0.106, -130);
        picture(1);
    }
}
/* How many puffs have left just there, in the last quarter of a second. */
static u32 fresh_smoke(int craft, double large) {
    const ps2_wreck_object *o = &world.object[craft];
    const double fast = sqrt(o->speed[0] * o->speed[0] + o->speed[1] * o->speed[1] + o->speed[2] * o->speed[2]);
    double m[3] = { 0 };
    u32 n = 0;
    for (int k = 0; k < 3; k++) {
        const double d = o->at[k] - cam.at[k];
        m[0] += d * cam.right[k]; m[1] += d * cam.down[k]; m[2] += d * cam.ahead[k];
    }
    for (u32 i = 0; i < puffs; i++) {
        const ps2_wreck_puff *p = &puff[i];
        n += p->kind == PS2_WRECK_SMOKE && p->seed >> 24 & 1 && p->age < 0.25f && sqrt(pow(p->a[0] - m[0], 2) + pow(p->a[1] - m[1], 2) + pow(p->a[2] - m[2], 2)) < 12 * large + 0.25 * fast;
    }
    return n;
}
/* How much of the trail is before a place, but not just there: how many times over it would hide that. */
static double before(const double at[3]) {
    double m[3] = { 0 }, far, all = 0;
    for (int k = 0; k < 3; k++) {
        const double d = at[k] - cam.at[k];
        m[0] += d * cam.right[k]; m[1] += d * cam.down[k]; m[2] += d * cam.ahead[k];
    }
    far = sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
    for (u32 i = 0; i < puffs; i++) {
        const ps2_wreck_puff *p = &puff[i];
        double off = 1;
        if (p->kind != PS2_WRECK_SMOKE || !(p->seed >> 24 & 1)) continue;
        for (int s = -16; s <= 16; s++) {
            double q[3], t = 0, d = 0;
            for (int k = 0; k < 3; k++) q[k] = p->a[k] + p->b[k] * s / 16.0, t += q[k] * m[k] / far;
            for (int k = 0; k < 3; k++) d += pow(q[k] - m[k] / far * t, 2);
            if (t > 0 && t < far - 20) off = fmin(off, d / p->ra / p->ra);
        }
        all += 2.5 * p->solid * pow(1 - off, 3);
    }
    return all;
}

static void trails(void) {
    for (int run = 0; run < 12; run++) {        /* no two of them break in the same way; from a large one the tail comes off with the first tear, or a part of that */
        static const struct { double large; int place; } some[12] = { { 1, 0 }, { 1, 1 }, { 1, 2 }, { 1, 3 }, { 1, 4 }, { 1, 5 }, { 2, 40 }, { 2, 57 }, { 2, 59 }, { 3, 26 }, { 3, 27 }, { 3, 28 } };
        const ps2_wreck_object *o = &world.object[1];
        const double large = some[run].large;
        const int two = run % 3 == 1;           /* another one falls as well, but not here */
        float wide = 0, old = 0;
        u32 least = 99;
        int when = 0;
        craft(large);
        begin(2 + two);
        for (int i = 0; i < 2 + two; i++) world.object[i].at[1] = 53 * some[run].place, world.object[i].at[2] = 7000, world.object[i].type = (u8)(0x30 + large);
        if (two) world.object[2].at[0] = 3000;
        cam.at[2] = 7008;
        fly(30);
        if (two) world.object[2].hp = 0, fly(2);
        world.object[1].hp = 0;
        for (int s = 1; s <= 28; s++) {         /* it burns for as long as it falls, and all that smoke comes from what the game lets fall, not from what comes off */
            sink(1, 60);
            look_at(o->at, 250, 0, 0);
            look();
            if (fresh_smoke(1, large) < least) least = fresh_smoke(1, large), when = s;
            for (u32 j = 0; j < puffs && s == 6; j++) if (puff[j].kind == PS2_WRECK_SMOKE && puff[j].seed >> 24 & 1) wide = fmaxf(wide, puff[j].ra), old = fmaxf(old, puff[j].age);
            if (s != 3) continue;
            {   const double fast = sqrt(o->speed[1] * o->speed[1] + o->speed[2] * o->speed[2]), y = o->speed[1] / fast, z = o->speed[2] / fast;
                const double back[3] = { o->at[0] - 60, o->at[1] - 35 * y, o->at[2] - 35 * z }, along[3] = { o->at[0], o->at[1] - 100 * y, o->at[2] - 100 * z };
                const double beside = before(back);
                double behind, front;
                look_at(o->at, 0, -300 * y, -300 * z + 40);
                look();
                behind = before(o->at);
                look_at(along, 0, 400 * y, 400 * z);    /* from ahead the wreck is before its trail */
                look();
                front = before(along);
                if (large == 1) CHECK(beside > 1.5, "run %d: from the side its smoke hides what is behind it only %.2f times", run, beside);
                CHECK(behind < 0.7, "run %d: from behind its smoke hides the wreck %.2f times", run, behind);
                if (large == 1) CHECK(front > 2, "run %d: from ahead its smoke is thin, %.2f times", run, front);
            }
        }
        CHECK(least >= 13 && least < 99, "run %d: after %d s it leaves %u puffs in a quarter of a second", run, when, least);
        CHECK(wide > 9 && old > 3.5f, "run %d: its trail gets %.1f m wide and %.1f s old", run, 2 * wide, old);
    }
    {   /* the game takes it away high up in the air: all of it falls on until it is down */
        const ps2_wreck_object *o = &world.object[1];
        int s, last = 0;
        world.object[1].kind = 0xFF;
        for (s = 0; s < 1000 && ps2_wreck_count(); s++) {
            const double sea[3] = { o->at[0], o->at[1], 0 };
            sink(1, 60);
            look_at(sea, 6000, 0, 0);
            look();
            if (corners) last = s;
        }
        CHECK(!ps2_wreck_count() && last > 12 && s - last > 2, "after %d s a wreck is over, some of it is seen until %d s", s, last);
    }
    craft(1);

    begin(PS2_WRECK_MOST + 2);                  /* one that is down makes room before one that is still in the air, however old that is */
    for (int i = 0; i < PS2_WRECK_MOST + 2; i++) world.object[i].at[0] = 150.0 * i;
    fly(30);
    for (int i = 0; i < PS2_WRECK_MOST + 2; i++) world.object[i].at[2] = i == PS2_WRECK_MOST ? 40 : 5000;
    for (int i = 1; i <= PS2_WRECK_MOST; i++) world.object[i].hp = 0, sink(i, 1);
    for (int s = 0; s < 8 * 60; s++) {
        for (int i = 1; i < PS2_WRECK_MOST; i++) world.object[i].speed[2] = -60;
        world.object[PS2_WRECK_MOST].speed[2] = -30;
        picture(1);
        if (s < 5 * 60) continue;
        look_at(world.object[3].at, 0, 900, 0);
        if (s == 5 * 60) {                      /* and none of their smoke has gone before its time */
            u32 old = 0;
            look();
            for (u32 j = 0; j < puffs; j++) old += puff[j].kind == PS2_WRECK_SMOKE && puff[j].seed >> 24 & 1 && puff[j].age > 3.2f;
            CHECK(puffs < 6144, "with %u wrecks at one time there are %u puffs", ps2_wreck_count(), puffs);
            CHECK(old > 220, "with %u wrecks at one time there are only %u puffs older than 3.2 s", ps2_wreck_count(), old);
            world.object[PS2_WRECK_MOST + 1].hp = 0;
        }
    }
    look();
    CHECK(ps2_wreck_count() == PS2_WRECK_MOST && fresh_smoke(1, 1) >= 13, "the oldest has made room for another one, not that which is down: %u puffs", fresh_smoke(1, 1));
}

static void flight(void) {
    u32 first[40], h, after;
    double was[3];
    int i, k, shown = 0;
    craft(1);
    for (int run = 0; run < 2; run++) {
        begin(2);
        for (i = 0; i < 30; i++) { picture(1); follow(); }
        CHECK(!ps2_wreck_count() && !hide[0] && !hide[1], "a wreck before the shot");
        CHECK(!look() || !corners, "%u corners before the shot", corners);
        world.object[1].hp = 0;
        for (i = 0; i < 240; i++) {
            picture(1);
            if (i < 120) {                      /* the game lets it fall for two seconds; its own model is not seen any more */
                CHECK(ps2_wreck_count() == 1 && !hide[0] && hide[1], "step %d: %u wrecks, hidden %d %d", i, ps2_wreck_count(), hide[0], hide[1]);
                world.object[1].speed[2] -= 0.1;
            } else if (i == 120) world.object[1].kind = 0xFF, world.object[1].type = 0;
            if (i % 8) continue;
            h = look();
            if (!run) first[i / 8] = h, sound("one");
            CHECK(first[i / 8] == h, "step %d: the second time it falls in another way", i);
            CHECK(puffs > 20 && corners > 300, "step %d: %u corners, %u puffs", i, corners, puffs);
        }
        for (k = 0, shown = 0; k < PS2_WRECK_PIECES; k++) shown += uniform.state[k][0] > 0;
        CHECK(shown >= 3 && shown <= PS2_WRECK_PIECES, "%d pieces", shown);
    }
    h = look();
    for (i = 0; i < 20; i++) picture(0);        /* a pause */
    CHECK(look() == h, "it goes on in a pause");
    world.clock -= 3;                           /* a picture that was begun earlier */
    ps2_wreck_picture(&world, &list, &cam, paint, fresh, hide);
    world.clock += 3;
    CHECK(look() == h && ps2_wreck_count() == 1, "an older picture changes it");
    h = 0;
    for (k = 0; k < 3; k++) was[k] = uniform.piece[0][2][k];
    for (i = 0; i < 200 * 60 && ps2_wreck_count(); i++) picture(1), h++;
    CHECK(h > 28 * 60 && !ps2_wreck_count(), "a wreck from 1500 m lasts %.1f s", h / 60.0);
    for (i = 0; i < 6 * 60; i++) picture(1);
    look();
    CHECK(!corners && !puffs && isfinite(was[0]), "%u corners and %u puffs are left of it", corners, puffs);

    {   /* now and then the memory is a step ahead of the picture, or behind it: that must not be seen */
        static ps2_wreck_corner good[MOST];
        u32 n = 0;
        for (int run = 0; run < 2; run++) {
            begin(2);
            for (i = 0; i < 30; i++) { picture(1); follow(); }
            world.object[1].hp = 0;
            for (i = 0; i < 90; i++) {
                const int off = run ? (i % 7 == 3) - (i % 11 == 5) : 0;
                double worst = 0;
                world.clock++;
                for (u32 j = 0; j < 2; j++) for (k = 0; k < 3; k++) world.object[j].at[k] += world.object[j].speed[k] / 60.0;
                draw();
                for (u32 j = 0; j < 2; j++) for (k = 0; k < 3; k++) world.object[j].at[k] += off * world.object[j].speed[k] / 60.0;
                world.clock += (u32)off;
                ps2_wreck_picture(&world, &list, &cam, paint, fresh, hide);
                world.clock -= (u32)off;
                for (u32 j = 0; j < 2; j++) for (k = 0; k < 3; k++) world.object[j].at[k] -= off * world.object[j].speed[k] / 60.0;
                CHECK(hide[1] && !hide[0], "step %d, off by %d: hidden %d %d", i, off, hide[0], hide[1]);
                if (i < 89) { follow(); continue; }
                look();
                if (!run) { memcpy(good, corner, corners * sizeof *corner); n = corners; continue; }
                for (u32 j = 0; j < corners && j < n; j++) for (k = 0; k < 3; k++) worst = fmax(worst, fabs(corner[j].at[k] - good[j].at[k]));
                CHECK(corners == n && worst < 0.05, "a wreck in pictures that are a step off: %u corners instead of %u, %.3f away", corners, n, worst);
            }
        }
    }

    {   /* the picture shows a step between two readings: that is found, and nothing else fits */
        static ps2_wreck_world then, now, mid;
        const double yaw = 0.05;
        begin(3);
        for (i = 0; i < 10; i++) { picture(1); follow(); }
        then = now = world;
        now.clock += 2;
        for (u32 j = 0; j < 3; j++) for (k = 0; k < 3; k++) {
            now.object[j].at[k] += now.object[j].speed[k] * 2 / 60.0;
            world.object[j].at[k] += world.object[j].speed[k] / 60.0;
        }
        now.object[1].turn[2][0] = (float)sin(yaw); now.object[1].turn[2][1] = (float)cos(yaw);
        now.object[2].type++;                   /* another one by then */
        now.object[1].hp = 0;
        draw();
        CHECK(ps2_wreck_fits(&then, &list, &cam) == 0 && ps2_wreck_fits(&now, &list, &cam) == 0, "%u and %u models fit a step beside", ps2_wreck_fits(&then, &list, &cam), ps2_wreck_fits(&now, &list, &cam));
        CHECK(ps2_wreck_fits(&world, &list, &cam) == 3, "only %u models fit", ps2_wreck_fits(&world, &list, &cam));
        ps2_wreck_between(&then, &now, 0.5, &mid);
        CHECK(mid.clock == then.clock + 1 && mid.object[1].hp, "half way it is step %u, hit points %d", mid.clock - then.clock, mid.object[1].hp);
        CHECK(ps2_wreck_fits(&mid, &list, &cam) == 2, "%u models fit half way", ps2_wreck_fits(&mid, &list, &cam));
        CHECK(fabs(mid.object[1].turn[2][0] - sin(yaw / 2)) < 1e-4 && fabs(mid.object[1].turn[2][1] - cos(yaw / 2)) < 1e-4, "half way it is turned %f %f", mid.object[1].turn[2][0], mid.object[1].turn[2][1]);
        CHECK(!memcmp(&mid.object[2], &then.object[2], sizeof mid.object[2]), "half an aircraft of another type");
        now.scene++;
        ps2_wreck_between(&then, &now, 0.5, &mid);
        CHECK(!memcmp(&mid, &then, sizeof mid), "half way into the next scene");
        cam.ok = 0;
        CHECK(!ps2_wreck_fits(&world, &list, &cam), "models fit without a camera");
        cam.ok = 1;
    }

    for (int run = 0; run < 12; run++) {        /* its smoke has no gap, however fast it is: seen from the side, from the wreck back */
        const double fast = run % 2 ? 1100 : 220;
        static u8 joined[PUFFS];
        static u16 next[PUFFS];
        double back = 0, front = -1e9;
        u32 found = 0;
        begin(2);
        for (u32 j = 0; j < 2; j++) world.object[j].speed[1] = (float)fast, world.object[j].at[1] = 37 * run;      /* each falls in another way */
        for (i = 0; i < 30; i++) { picture(1); follow(); }
        world.object[1].hp = 0;
        for (i = 0; i < 60; i++) { picture(1); follow(); }
        cam = (ps2_cloud_camera){ .ok = 1, .right = { 0, 1, 0 }, .down = { 0, 0, -1 }, .ahead = { -1, 0, 0 }, .at = { world.object[1].at[0] + 2000, world.object[1].at[1], 1500 },
                                  .fx = 377, .fy = 586, .cx = 256.5, .cy = 224.5, .depth = { 5.7, 0 } };
        look();
        for (u32 j = 0; j < puffs; j++) if (puff[j].kind == PS2_WRECK_SMOKE && puff[j].seed >> 24 & 1) front = fmax(front, puff[j].a[0] + fabs(puff[j].b[0]));
        CHECK(front > -5 && front < 2.5, "at %.0f m/s the smoke begins %.1f m ahead of its middle", fast, front);
        memset(joined, 0, sizeof joined);
        for (u32 j = 0; j < puffs; j++) if (puff[j].kind == PS2_WRECK_SMOKE && puff[j].a[0] + fabs(puff[j].b[0]) > -6) joined[j] = 1, next[found++] = (u16)j;
        for (u32 l = 0; l < found; l++) {       /* from one to those that touch it; the smoke of its parts goes another way */
            const ps2_wreck_puff *p = &puff[next[l]];
            back = fmin(back, p->a[0] - fabs(p->b[0]));
            for (u32 j = 0; j < puffs; j++) if (puff[j].kind == PS2_WRECK_SMOKE && !joined[j] && touch(p, &puff[j])) joined[j] = 1, next[found++] = (u16)j;
        }
        CHECK(back < -0.36 * fast, "at %.0f m/s the smoke has a gap %.0f m behind the wreck", fast, -back);
    }

    for (int run = 0; run < 8; run++) {         /* another camera, twice in a row or once: sparks fly apart from the first picture on, and do not turn round in the next */
        double way[2][3];
        begin(2);
        for (i = 0; i < 30; i++) { picture(1); follow(); }
        world.object[1].hp = 0;
        for (i = 0; i < 4 + run % 4; i++) { picture(1); follow(); }
        if (run > 3) { cam.at[0] -= 300; picture(1); }
        cam.at[0] += run > 3 ? 320 : run % 2 ? 25 : -40;
        for (int then = 0; then < 2; then++) {
            u32 many = 0;
            cam.at[1] = world.object[0].at[1] - (run / 2 % 2 ? 90 : 35);
            picture(1);
            look();
            memset(way[then], 0, sizeof way[then]);
            for (u32 j = 0; j < puffs; j++) {
                const ps2_wreck_puff *p = &puff[j];
                const double x = p->b[0] - p->a[0], y = p->b[1] - p->a[1], z = p->b[2] - p->a[2], n = sqrt(x * x + y * y + z * z);
                if (p->kind != PS2_WRECK_SPARK || n < 1e-6) continue;
                way[then][0] += x / n, way[then][1] += y / n, way[then][2] += z / n;
                many++;
            }
            CHECK(many > 30, "%u sparks after a cut", many);
            for (int k = 0; k < 3; k++) way[then][k] /= many;
        }
        {   const double all = sqrt(way[0][0] * way[0][0] + way[0][1] * way[0][1] + way[0][2] * way[0][2]),
                         turned = sqrt(pow(way[0][0] - way[1][0], 2) + pow(way[0][1] - way[1][1], 2) + pow(way[0][2] - way[1][2], 2));
            CHECK(all < 0.8 && turned < 0.35, "after a cut the sparks go one way (%.2f), in the next picture another (%.2f)", all, turned);
        }
    }

    {   u32 right_before = 0, sharp = 0;        /* sparks right before the camera are out of focus: wide and faint, and never a beam across the picture */
        for (int run = 0; run < 6; run++) {
            begin(2);
            for (i = 0; i < 30; i++) { picture(1); follow(); }
            world.object[1].hp = 0;
            for (i = 0; i < 40; i++) {
                cam.at[0] = world.object[1].at[0] + (run % 3 - 1) * 6, cam.at[1] = world.object[1].at[1] - (run < 3 ? 14 : 30), cam.at[2] = world.object[1].at[2];
                picture(1);
                look();
                for (u32 j = 0; j < puffs; j++) {
                    const ps2_wreck_puff *p = &puff[j];
                    const double z = p->a[2], len = sqrt(pow(p->b[0] - p->a[0], 2) + pow(p->b[1] - p->a[1], 2) + pow(p->b[2] - p->a[2], 2));
                    if (p->kind != PS2_WRECK_SPARK || len < 1e-6 || p->ra > 0.0061 * z + 0.0201 || z < 0.8) continue;      /* or it is a burning fragment */
                    CHECK(len < 0.063 * z, "a spark %.1f m ahead is %.2f m long", z, len);
                    CHECK(p->age >= 0 && p->age < 1 && p->ra > 0 && p->solid >= 0 && p->solid <= 1, "a spark %.1f m ahead: %f out of focus, %f wide, %f strong", z, p->age, p->ra, p->solid);
                    if (z > 21) { CHECK(p->age == 0, "a spark %.1f m ahead is out of focus", z); sharp++; }
                    if (z < 2.5) { CHECK(p->age > 0.6 && p->solid < 0.25 && p->ra > 0.02, "a spark %.1f m ahead: %f out of focus, %f wide, %f strong", z, p->age, p->ra, p->solid); right_before++; }
                }
            }
        }
        CHECK(right_before > 20 && sharp > 200, "%u sparks right before the camera, %u far from it", right_before, sharp);
    }

    begin(2);                                   /* a new try in the middle of it: gone at once */
    for (i = 0; i < 30; i++) { picture(1); follow(); }
    world.object[1].hp = 0;
    for (i = 0; i < 60; i++) { picture(1); follow(); }
    look();
    CHECK(ps2_wreck_count() == 1 && puffs, "no wreck");
    begin(2);
    picture(1);
    look();
    CHECK(!ps2_wreck_count() && !corners && !puffs, "%u wrecks of the last try", ps2_wreck_count());

    begin(2);                                   /* parked, or replaced by another one: nothing breaks */
    for (i = 0; i < 30; i++) { picture(1); follow(); }
    world.object[1].speed[1] = 5;
    world.object[1].at[2] = 22;                 /* on a ship */
    for (i = 0; i < 90; i++) picture(1);
    world.object[1].hp = 0;
    picture(1);
    CHECK(!ps2_wreck_count(), "a parked one breaks apart");
    begin(2);                                   /* one that hardly moves, but high up */
    for (i = 0; i < 30; i++) { picture(1); follow(); }
    world.object[1].speed[1] = 5;
    for (i = 0; i < 90; i++) picture(1);
    world.object[1].hp = 0;
    picture(1);
    CHECK(ps2_wreck_count() == 1, "one that hardly moves falls in one piece");
    begin(2);
    for (i = 0; i < 30; i++) { picture(1); follow(); }
    world.object[1].hp = 0;
    world.object[1].type = 0x31;
    picture(1);
    CHECK(!ps2_wreck_count(), "another aircraft in its place breaks apart");

    begin(CRAFT);                               /* all at once */
    for (i = 0; i < 40; i++) { picture(1); follow(); }
    for (i = 1; i < CRAFT; i++) world.object[i].hp = 0;
    for (i = 0; i < 300; i++) {
        picture(i % 3);
        CHECK(ps2_wreck_count() == PS2_WRECK_MOST, "%u of %d", ps2_wreck_count(), CRAFT - 1);
        if (i % 20 == 0) { look(); sound("many"); }
    }
    corners = ps2_wreck_solid(&cam, corner, 3000, group, &groups, &uniform);
    puffs = ps2_wreck_puffs(&cam, 900, puff, 500);
    CHECK(corners <= 3000 && puffs <= 500, "%u corners and %u puffs do not fit", corners, puffs);

    for (int through = 0; through < 3; through++) {     /* oil: only when the camera passes where it broke apart; another camera has none */
        float oil[3], most = 0, held[3];
        int seen = 0;
        begin(2);
        for (i = 0; i < 30; i++) { picture(1); follow(); }
        world.object[1].hp = 0;
        after = 0;
        for (i = 0; i < 420; i++) {
            picture(1);
            cam.at[0] = !through ? 160 : !after ? 0 : through == 2 ? 300 : fmin(fmax(cam.at[0], 16) + 2, 160);     /* out of it as soon as there is some */
            cam.at[2] = 1500;
            cam.at[1] = world.object[0].at[1] - 60;
            ps2_wreck_oil(oil);
            CHECK(oil[0] >= 0 && oil[0] <= 1 && oil[1] >= 0 && oil[1] <= 4.42f, "oil %f for %f s", oil[0], oil[1]);
            if (oil[0] > most) most = oil[0];
            seen += oil[0] > 0;
            if (oil[0] > 0 && !after) {
                after = 1;
                picture(0);
                ps2_wreck_oil(held);
                CHECK(!memcmp(held, oil, sizeof oil), "the oil runs in a pause");
            }
        }
        CHECK(!through ? most == 0 : most > 0.3f && oil[0] == 0 && (through == 2 ? seen <= 2 : abs(seen - 264) < 5), "%s: oil %.2f for %d steps, %.2f at the end",
              !through ? "far beside it" : through == 2 ? "through it and cut" : "through it", most, seen, oil[0]);
    }
    explosions();
    streaks();
    memset(&world, 0, sizeof world);            /* no mission: nothing at all */
    ps2_wreck_picture(&world, &list, &cam, paint, fresh, hide);
    CHECK(!ps2_wreck_count(), "a wreck without a mission");
}

/* ---- where one comes down ---- */

#define MADE_OF(p) ((p)->seed >> 25 & 3u)       /* 1 water, 2 earth */
static struct { float high, rise; int water; } ground;      /* made up: so high at 0 0, rising to the east */
static int ground_at(double east, double north, ps2_land_spot *s) {
    const double n = sqrt(1 + ground.rise * ground.rise);
    (void)north;
    s->high = (float)(ground.high + ground.rise * east);
    s->way[0] = (float)(-ground.rise / n); s->way[1] = 0; s->way[2] = (float)(1 / n);
    s->colour[0] = 0.5f; s->colour[1] = 0.4f; s->colour[2] = 0.3f;
    s->water = ground.water;
    return 1;
}
typedef struct { u32 spray, dust, spikes, drops, lit, fire, smoke, ahead; double low, wide, high, north; float hot; } heap;    /* what is within 90 m of a place; north: how far that way its water or dust is; ahead: sparks farther out than the fire at first */
static heap heap_at(const double at[3]) {
    heap h = { .low = 1e9 };
    look();
    for (u32 i = 0; i < puffs; i++) {
        const ps2_wreck_puff *p = &puff[i];
        double w[3], tip[3], off;
        const u32 made = MADE_OF(p);
        for (int k = 0; k < 3; k++) {
            w[k] = cam.at[k] + p->a[0] * cam.right[k] + p->a[1] * cam.down[k] + p->a[2] * cam.ahead[k];
            tip[k] = p->b[0] * cam.right[k] + p->b[1] * cam.down[k] + p->b[2] * cam.ahead[k];
        }
        off = hypot(w[0] - at[0], w[1] - at[1]);
        if (off > 90 || fabs(w[2] - at[2]) > 150) continue;
        if (p->kind == PS2_WRECK_SMOKE && made) {
            if (made == 1) h.spray++; else h.dust++;
            h.lit += p->seed >> 24 & 1;
            h.low = fmin(h.low, w[2] - at[2]);
            h.wide = fmax(h.wide, off);
            h.north += w[1] - at[1];
            h.high = fmax(h.high, w[2] + fabs(tip[2]) - at[2]);
            if (made == 2) CHECK((u32)p->heat % 256 > 100 && (u32)p->heat % 256 < 150 && (u32)p->heat / 65536 < (u32)p->heat % 256, "the dust has the colour %06X", (u32)p->heat);
        } else if (p->kind == PS2_WRECK_SPIKE && made) h.spikes++;
        else if (p->kind == PS2_WRECK_OIL && made) h.drops++;
        else if (p->kind == PS2_WRECK_SPARK) h.ahead += hypot(off, w[2] - at[2]) > 22;
        else if (p->kind == PS2_WRECK_SMOKE && !(p->seed >> 24 & 1)) {
            h.smoke++;
            if (p->heat > 0.2f) h.fire++;
            h.hot = fmaxf(h.hot, p->heat);
        }
    }
    if (h.spray + h.dust) h.north /= h.spray + h.dust;
    return h;
}
/* It falls until its body is down; where that is. */
static int until_down(int craft, double at[3], int most) {
    const double *m = world.object[craft].at;
    for (int i = 1; i <= most; i++) {
        double was[3];
        ps2_land_spot s;
        memcpy(was, m, sizeof was);
        sink(craft, 1);
        s.high = 0;
        if (surface_set) ground_at(m[0], m[1], &s);
        if (m[2] > s.high) continue;
        memcpy(at, m, sizeof was);
        at[2] = s.high;
        for (int k = 0; k < 3; k++) world.object[craft].speed[k] = 0;      /* the game leaves it there */
        world.object[craft].at[2] = s.high;
        return i;
    }
    return 0;
}

static void impacts(void) {
    ps2_wreck_foam foam;
    double at[3];
    float metres, side_, size;
    int water, steps, told, times;
    heap h;
    ground.high = 0; ground.rise = 0; ground.water = 1;
    for (int run = 0; run < 3; run++) {         /* 0 into the sea, 1 into the ground, on a slope, 2 into a river there */
        surface_set = run > 0;
        ground.high = 90; ground.rise = 0.2f; ground.water = run == 2;
        ps2_wreck_ground(run ? ground_at : NULL);
        begin(2);
        world.object[1].at[2] = 520;
        fly(30);
        world.object[1].hp = 0;
        fly(4);
        look_at(world.object[1].at, 700, 0, 60);
        steps = until_down(1, at, 60 * 60);
        CHECK(steps > 60, "run %d: it is down after %d steps", run, steps);
        CHECK(!ps2_wreck_heard(&cam, &metres, &side_, &size, &water), "run %d: it is heard at once", run);
        look_at(at, 0, -260, 90);
        cam.at[0] += 40;                        /* it lies on the left */
        h = heap_at(at);
        CHECK(run == 1 ? !h.spray && h.dust >= 25 : h.spray >= 25 && !h.dust, "run %d: %u puffs of water, %u of earth", run, h.spray, h.dust);
        CHECK(h.lit > 0.8f * (h.spray + h.dust), "run %d: %u of %u in the light of its fire", run, h.lit, h.spray + h.dust);
        CHECK(h.spikes >= 14 && (run == 1) == !h.drops, "run %d: %u spikes and %u drops of water", run, h.spikes, h.drops);
        times = 0;
        for (int i = 1; i <= 40 * 60; i++) {
            const float *m = NULL;              /* its foam; what has come off it falls elsewhere */
            const int all = i == 8 || i == 30 || i == 60 || i == 150 || i == 300 || i == 600 || i == 900 || i == 2000;
            const double far = sqrt(pow(at[0] - cam.at[0], 2) + pow(at[1] - cam.at[1], 2) + pow(at[2] - cam.at[2], 2));
            picture(1);
            if (ps2_wreck_heard(&cam, &metres, &side_, &size, &water)) {
                times++;
                CHECK(fabs(i / 60.0 - far / 1050) < 0.06, "run %d: heard after %.2f s, %.0f m away", run, i / 60.0, far);
                CHECK(fabs(metres - far) < 8 && side_ < -0.05f && side_ > -0.5f && size > 0.7f && size < 1.4f && water == (run != 1), "run %d: heard %.0f m away, side %.2f, size %.2f, water %d", run, metres, side_, size, water);
            }
            if (!all) continue;
            h = heap_at(at);
            sound("where one came down");
            ps2_wreck_marks(&cam, &foam);
            for (int n = 0; n < PS2_WRECK_MARKS; n++)
                if (foam.mark[n][2] > 0 && hypot(foam.mark[n][0] + cam.at[0] - at[0], foam.mark[n][1] + cam.at[1] - at[1]) < 6) m = foam.mark[n];
            CHECK((m != NULL) == (run == 0 && i < 510), "run %d: after %.1f s there is %s foam", run, i / 60.0, m ? "" : "no");
            if (m) {
                const float left = m[3] - floorf(m[3]);
                CHECK(m[2] > (i > 90 ? 26 : 6) && m[2] < 40, "after %.1f s the foam reaches %.1f m", i / 60.0, m[2]);
                CHECK(i <= 150 ? left > 0.9f : i < 400 || left < 0.35f, "after %.1f s %.2f of the foam is left", i / 60.0, left);
                CHECK(m[0] > -60 && m[1] > 200 && m[1] < 320, "foam at %.0f %.0f", m[0], m[1]);
            }
            if (i == 8) CHECK(h.ahead >= 60, "run %d: %u sparks fly ahead of its fire", run, h.ahead);
            if (i == 30) CHECK(h.fire >= 20 && h.hot > 0.8f && (run == 1 ? h.high > 10 : h.high > 34) && h.high < 75, "run %d: after half a second %u lumps burn %.2f, it is thrown %.0f m high", run, h.fire, h.hot, h.high);
            if (i == 150) CHECK(run == 1 ? h.dust > 10 : h.spray > 25, "run %d: after 2.5 s %u of water and %u of earth are there", run, h.spray, h.dust);
            if (i == 900) CHECK(run == 1 ? h.fire >= 5 && h.smoke > 60 : !h.smoke && !h.spray, "run %d: after 15 s %u burn, %u of smoke, %u of water", run, h.fire, h.smoke, h.spray);
            if (i == 2000) CHECK(!h.smoke && !h.dust && !h.spray && !h.spikes, "run %d: after 33 s %u of smoke and %u of dust", run, h.smoke, h.dust);
            CHECK(!(h.spray + h.dust) || h.low > -12, "run %d: after %.1f s something is thrown up from %.0f m below", run, i / 60.0, h.low);
        }
        CHECK(!ps2_wreck_any(), "run %d: 40 s later there is still something", run);
        CHECK(times == 1, "run %d: heard %d times", run, times);
    }

    /* the player flies into the ground: the game holds the aircraft there and has a sound of its own for that */
    surface_set = 1;
    ground.high = 40; ground.rise = 0; ground.water = 0;
    /* 1: he is shot down, high up; 2: into the ground in a replay, where he keeps his speed; 3: shot down over the sea;
       4: a replay again, its last step is short, and only after some more he is gone; 5: with the nose first, whose tip
       touches the ground when his middle is still 15 m above; 6: shot down on level flight at that height; 7: as 4, but
       for a second and a half before that there is no picture; 8: for a second there is none, and then he is gone */
    for (int run = 0; run < 9; run++) {
        const int hit = run == 1 || run == 3 || run == 6;
        float level[3][3];
        begin(1);
        ground.water = run == 3;
        memcpy(level, world.object[0].turn, sizeof level);
        if (run == 5) for (int k = 0; k < 3; k++) { world.object[0].turn[1][k] = level[2][k]; world.object[0].turn[2][k] = level[1][k]; world.object[0].turn[0][k] = -level[0][k]; }
        world.object[0].at[2] = run == 6 ? 55 : hit ? 700 : 60;
        world.object[0].speed[2] = hit ? 0 : -60;
        fly(hit ? 30 : 18);
        if (run == 4) {
            for (int k = 0; k < 3; k++) world.object[0].speed[k] *= 0.05;
            for (int i = 0; i < 5; i++) { world.object[0].at[2] = 46; picture(1); }
        }
        if (run == 7) {
            for (int k = 0; k < 3; k++) world.object[0].speed[k] *= 0.05;
            world.object[0].at[2] = 50.5;
            picture(90);
        }
        world.object[0].hp = 0;
        if (!hit) world.object[0].at[2] = run == 5 ? 55 : 46;
        if (!run || run == 8) for (int k = 0; k < 3; k++) world.object[0].speed[k] = 0;
        memcpy(at, world.object[0].at, sizeof at);
        at[2] = 40;
        look_at(at, 0, -300, 90);
        picture(run == 8 ? 60 : 1);
        h = heap_at(at);
        if (!hit) CHECK(h.wide < (run == 4 || run == 7 ? 30 : 15) && h.high < 8, "run %d: an explosion that has just begun is %.0f m wide and %.0f m high", run, h.wide, h.high);
        CHECK(hit ? !h.dust : h.lit >= 25 && (run == 5 || h.lit == h.dust), "run %d: the player's own throws up %u of earth, %u of it lit", run, h.dust, h.lit);
        for (int i = 0; i < 6; i++) { if (run == 2) for (int k = 0; k < 3; k++) world.object[0].at[k] -= world.object[0].speed[k] / 60; picture(1); }    /* it stays there */
        h = heap_at(at);
        if (!hit) CHECK(h.fire >= 20 && h.fire <= 45, "run %d: %u lumps of fire: one explosion, not two", run, h.fire);
        if (!hit) CHECK(corners < 250, "run %d: %u corners: more than what is flung away", run, corners);
        if (!hit) CHECK(h.north > 4.0, "run %d: its dust goes %.2f m onwards", run, h.north);
        told = 0;
        if (hit) {                              /* the game stops it a little above the ground, and that is where it explodes */
            while (world.object[0].at[2] > 50) sink(0, 1);
            memcpy(at, world.object[0].at, sizeof at);
            look_at(at, 0, -300, 90);
            h = heap_at(at);
            CHECK(h.dust <= (run == 6 ? 4 : 0) && !h.spray, "run %d: %u of earth and %u of water before it is down", run, h.dust, h.spray);    /* so low a sheet of skin may be down before it */
            for (int k = 0; k < 3; k++) world.object[0].speed[k] = 0;
            for (int i = 0; i < 3; i++) picture(1);
            h = heap_at(at);
            CHECK((run == 3 ? h.spray : h.dust) >= 25 && h.fire >= 10, "run %d: %u of earth, %u of water and %u lumps of fire as soon as the game stops it", run, h.dust, h.spray, h.fire);
        }
        for (int k = 0; k < 3; k++) world.object[0].speed[k] = 0;
        for (int i = 0; i < 300; i++) { picture(1); told += ps2_wreck_heard(&cam, &metres, &side_, &size, &water); }
        CHECK(told == (run == 3), "run %d: the player's own is heard %d times", run, told);     /* the game does the others */
    }

    /* what the game takes away high up falls on by itself, about as fast as those that it lets fall */
    surface_set = 0;
    ps2_wreck_ground(NULL);
    begin(2);
    fly(30);
    world.object[1].hp = 0;
    fly(40);
    world.object[1].kind = 0xFF;
    look_at(world.object[1].at, 3000, 0, 60);
    for (steps = 0; steps < 60 * 60; steps++) { picture(1); if (ps2_wreck_marks(&cam, &foam), foam.mark[0][2] > 0 && foam.mark[0][2] > 5) break; }
    CHECK(steps > 13 * 60 && steps < 21 * 60, "from 1500 m it takes %.1f s", steps / 60.0);
    told = 0;
    for (int i = 0; i < 40; i++) { picture(0); told += ps2_wreck_heard(&cam, &metres, &side_, &size, &water); }     /* a pause */
    CHECK(!told, "it is heard in a pause");
    begin(2);                                   /* a new try: nothing of the last one */
    picture(1);
    ps2_wreck_marks(&cam, &foam);
    CHECK(!foam.mark[0][2] && !ps2_wreck_any(), "foam of the last try");
    for (int i = 0; i < 600; i++) { picture(1); told += ps2_wreck_heard(&cam, &metres, &side_, &size, &water); }
    CHECK(!told, "a wreck of the last try is heard");

    /* the game puts one elsewhere, which looks like a speed of its own for a step: that is not how it flies on when it is hit soon after */
    begin(2);
    world.object[1].at[2] = 520;
    fly(30);
    {   double kept[3];
        memcpy(kept, world.object[1].speed, sizeof kept);
        world.object[1].speed[0] = 2400; world.object[1].speed[1] = -3400; world.object[1].speed[2] = -20600;
        picture(1);
        memcpy(world.object[1].speed, kept, sizeof kept);
    }
    fly(20);
    world.object[1].hp = 0;
    fly(10);
    ps2_wreck_marks(&cam, &foam);
    CHECK(!foam.mark[0][2], "one that was put elsewhere is down at once");

    /* all at once, with all that comes off them */
    begin(PS2_WRECK_MOST + 1);
    for (int i = 0; i <= PS2_WRECK_MOST; i++) world.object[i].at[2] = 200;
    fly(30);
    for (int i = 1; i <= PS2_WRECK_MOST; i++) world.object[i].hp = 0;
    steps = told = 0;
    for (int i = 0; i < 30 * 60; i++) {
        int n = 0;
        for (int j = 1; j <= PS2_WRECK_MOST; j++) if (world.object[j].at[2] <= 0) for (int k = 0; k < 3; k++) world.object[j].speed[k] = 0;
        else world.object[j].speed[2] = fmax(world.object[j].speed[2] - 0.106, -130);
        picture(1);
        ps2_wreck_marks(&cam, &foam);
        while (n < PS2_WRECK_MARKS && foam.mark[n][2] > 0) n++;
        for (int j = n; j < PS2_WRECK_MARKS; j++) CHECK(!foam.mark[j][2], "a mark behind the last one");
        steps = n > steps ? n : steps;
        while (ps2_wreck_heard(&cam, &metres, &side_, &size, &water)) told++;
        if (i % 97 == 0) { look(); sound("all down"); CHECK(puffs < PUFFS, "%u puffs", puffs); }
    }
    CHECK(steps >= 14, "at most %d patches of foam", steps);
    CHECK(told == PS2_WRECK_MOST, "%d of %d are heard", told, PS2_WRECK_MOST);
}

/* Split screen: the same moment once more, for a camera of its own.  The aircraft are 80 m apart, and the cameras stay 160 m
   behind them.  In the second half of the time the other camera is just where a model of the first view, taken for one
   of its own, would lie where the wreck is. */
static void two_views(void) {
    static const int when[] = { 14, 40, 90, 160 };
    u32 alone[4], hidden[2] = {0}, seen = 0;
    craft(1);
    for (int two = 0; two < 2; two++) {
        float oil[3], most[2] = {0};
        int n = 0;
        begin(3);
        for (int i = 0; i < 3; i++) world.object[i].at[0] = 80.0 * (i - 1);
        for (int step = 0; step < 200; step++) {
            if (step == 10) world.object[1].hp = 0;     /* the first camera flies through it */
            cam.at[0] = 0;
            cam.at[1] = world.object[0].at[1] - 160;
            cam.at[2] = 1500;
            list.from = 0;
            list.aside = two ? -128.0f : 0.0f;
            ps2_wreck_view(0);
            picture(1);
            for (u32 i = 0; i < list.models; i++) hidden[0] += hide[i];
            ps2_wreck_oil(oil);
            most[0] = fmaxf(most[0], oil[0]);
            if (n < 4 && step == when[n]) {
                const u32 h = look();
                if (two) CHECK(h == alone[n], "a second camera changes what the first one sees %d steps after the hit", step - 10);
                else alone[n] = h;
                n++;
            }
            if (two) {
                const u32 theirs = list.models;
                cam.at[0] = step < 100 ? 80 : 80 + 256.0 / 377.0 * 160;
                list.from = theirs;
                list.aside = 128.0f;
                ps2_wreck_view(1);
                draw();
                ps2_wreck_picture(&world, &list, &cam, paint, fresh, hide);
                for (u32 i = 0; i < theirs; i++) CHECK(!hide[i], "step %d: a model of the first view is taken for one of the second", step);
                for (u32 i = theirs; i < list.models; i++) hidden[1] += hide[i];
                CHECK(step < 20 || (hide[theirs + 1] == 1 && !hide[theirs + 2]), "step %d: the second camera sees %s", step, hide[theirs + 2] ? "another one hidden" : "the game's own beside the wreck");
                ps2_wreck_oil(oil);
                most[1] = fmaxf(most[1], oil[0]);
                look();
                seen += step >= 14 && step < 30 && corners > 600 && puffs > 100;
            }
        }
        CHECK(most[0] > 0.3f, "the first camera flew through it: oil %.2f", most[0]);
        CHECK(most[1] == 0, "the second camera is far beside it: oil %.2f", most[1]);
    }
    CHECK(hidden[0] > 100 && hidden[1] > 100, "hidden %u and %u times", hidden[0], hidden[1]);
    CHECK(seen == 16, "the second camera sees the wreck in %u of 16 steps", seen);
    ps2_wreck_view(0);
    list.from = 0;
    list.aside = 0;
}

int main(void) {
    reading();
    noting();
    flight();
    two_views();
    left_out();
    long_fall();
    trails();
    impacts();
    free(ram);
    CHECK(meetings > 1000, "only %u links of strands of oil meet", meetings);
    if (wrong) { printf("%d checks failed\n", wrong); return 1; }
    printf("wrecks: %u strips of a made-up aircraft are torn, fall and vanish as they should\n", shape_strips);
    return 0;
}
