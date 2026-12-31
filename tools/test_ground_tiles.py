"""Which draws are ground, run on the actual functions with a made-up map: the near tiles count as such in the missions where all
corners have one colour, where shadows lie over them, and where every corner has its own; a hangar does not.  No game data needed."""
from pathlib import Path
import subprocess
import tempfile
from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
video = (root/'runtime/src/ps2_video.c').read_text(encoding='utf-8')
def between(start, end):
    return video[video.index(start):video.index(end, video.index(start))]

code = r'''
#include "ps2_vk.h"
#include "ps2_land.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
'''
code += between('typedef struct {\n    u32 seq;', '/* a texture\'s replacement from')
code += r'''
#define GAME_STATES 5u
static vk_draw rep_draws[64];
static ps2_vk_vertex rep_verts[4096];
static u32 rep_ndraws, rep_nverts;
static u8 *ps2_ram_;
#define ps2_ram ps2_ram_
static struct { ps2_cloud_camera cam; } game[GAME_STATES];
static double view_middle(double w) { return 0.5 * w; }
'''
code += between('static float land_tint[3]', '/* A ground tile.')
code += between('static int like_ground(', "/* The clouds' shadow on a tile. */")
code += between('static int same_camera(', '\n}\n') + '\n}\n'
code += between('static int on_the_map(', '/* Finds which of them belongs to the picture')
code += r'''
enum { OBJECT = 0x1000000, BLOCKS = 0x1100000, HEIGHTS = 0x1101000, GROUPS = 0x1110000, TILES = 0x1111000,
       TABLE = 0x1120000, COLOURS = 0x1130000, PICTURES = 0x1140000 };
static u8 ram[32 << 20];
static int failed;
#define CHECK(ok, ...) do { if (!(ok)) { if (failed++ < 12) { printf(__VA_ARGS__); putchar('\n'); } } } while (0)
static u32 seed = 1;
static double rnd(void) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) / 16777216.0; }
static void word(u32 at, u32 v) { memcpy(ram + at, &v, 4); }

static ps2_cloud_camera camera(double x, double y, double z, double yaw, double pitch) {
    ps2_cloud_camera c;
    memset(&c, 0, sizeof c);
    c.ok = 1;
    c.at[0] = x; c.at[1] = y; c.at[2] = z;
    c.ahead[0] = sin(yaw) * cos(pitch); c.ahead[1] = cos(yaw) * cos(pitch); c.ahead[2] = sin(pitch);
    c.right[0] = cos(yaw); c.right[1] = -sin(yaw);
    c.down[0] = sin(yaw) * sin(pitch); c.down[1] = cos(yaw) * sin(pitch); c.down[2] = -cos(pitch);
    c.fx = 376.7; c.fy = 586.0; c.cx = 256.5; c.cy = 224.5;
    return c;
}

static vk_draw *draw(u32 wrap) {
    vk_draw *d = &rep_draws[rep_ndraws++];
    memset(d, 0, sizeof *d);
    d->topology = PS2_VK_TRIANGLES; d->first = rep_nverts; d->wrap = wrap; d->blend = 0x144u; d->depth = 0x1Fu; d->tex = 3;
    d->fb_w = 512; d->scissor[1] = 511; d->scissor[3] = 447;
    d->tile = 77;                                   /* whatever was there before */
    return d;
}

/* One square of the ground, half a tile wide, as the camera sees it and cut off to 1/16 of a pixel; own: each corner has its colour. */
static void square(const ps2_cloud_camera *c, vk_draw *d, int x, int z, int own, double lift) {
    static const int corner[6][2] = { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 0 }, { 1, 1 }, { 0, 1 } };
    const double half = 1024 / 4.92;
    for (int i = 0; i < 6; i++) {
        const double e = (x + corner[i][0]) * half, n = (z + corner[i][1]) * half;
        const double shade = own ? 30 + (int)(60 * rnd()) : 90;
        ps2_land_spot s;
        double v[3], a = 0, b = 0, far = 0;
        ps2_vk_vertex *o = &rep_verts[rep_nverts++];
        ps2_land_at(ram, e + 1e-6, n + 1e-6, &s);
        v[0] = e - c->at[0]; v[1] = n - c->at[1]; v[2] = s.high + lift - c->at[2];
        for (int k = 0; k < 3; k++) { a += v[k] * c->right[k]; b += v[k] * c->down[k]; far += v[k] * c->ahead[k]; }
        memset(o, 0, sizeof *o);
        o->x = (float)(floor((c->cx + c->fx * a / far) * 16) / 16);
        o->y = (float)(floor((c->cy + c->fy * b / far) * 16) / 16);
        o->q = (float)(1 / (4.92 * far)); o->z = 0.5f;
        o->r = o->b = (float)shade; o->g = (float)(own ? shade - 1 : 89);
    }
    d->count = rep_nverts - d->first;
}

static void picture(void) { rep_ndraws = rep_nverts = 0; }
static void seen_by(ps2_cloud_camera c) { memmove(&game[1], &game[0], (GAME_STATES - 1) * sizeof *game); game[0].cam = c; }

int main(void) {
    const ps2_cloud_camera level = camera(100, 100, 700, 0.3, -0.2), dive = camera(100, 100, 700, 0.3, -1.4), next = camera(103, 109, 690, 0.31, -1.4);
    u32 own;
    float far = 60000;
    ps2_ram_ = ram;
    word(0x410694, 0x20000000 | OBJECT);
    word(OBJECT + 0x08, BLOCKS); word(OBJECT + 0x0C, HEIGHTS); word(OBJECT + 0x1C, GROUPS);
    word(OBJECT + 0x20, TILES); word(OBJECT + 0x2C, TABLE); word(OBJECT + 0x34, COLOURS);
    memcpy(ram + OBJECT + 0xA4, &far, 4);
    for (int i = 0; i < 1024; i++) {
        ram[HEIGHTS + i] = (u8)(rnd() * 12);
        word(TABLE + 4 * i, 0x20000000 | (PICTURES + 256 * i));
    }
    for (int i = 0; i < 256; i++) ram[COLOURS + 4 * i + 3] = 128;
    game[0].cam = game[1].cam = game[2].cam = game[3].cam = game[4].cam = level;

    {   const ps2_cloud_camera unread = camera(90, 95, 705, 0.32, -0.2);    /* the camera was not read, and none lay there before: the far ones tell */
        picture();
        square(&unread, draw(10), 4, 12, 1, 0);
        vk_draw *between = draw(5); square(&unread, between, 1, 5, 1, 0);
        ground_find();
        CHECK(sea_ground(between), "a near tile beside a far one is not ground when its camera was not read");
    }
    for (own = 0; own < 2; own++) {                 /* between far tiles, as the game draws them; with one colour, and with one each */
        double sum = 0;
        u32 n = 0;
        picture();
        vk_draw *sky = draw(5); sky->tex = 0xFFFF; square(&level, sky, 3, 3, 1, 50);
        vk_draw *first = draw(5); square(&level, first, 1, 5, (int)own, 0);
        vk_draw *a = draw(10); square(&level, a, 4, 12, (int)own, 0);
        vk_draw *b = draw(5); square(&level, b, 2, 4, (int)own, 0);
        vk_draw *c = draw(10); square(&level, c, 6, 14, (int)own, 0);
        vk_draw *smoke = draw(5); smoke->depth = 6u; square(&level, smoke, 2, 6, 1, 20);
        vk_draw *thing = draw(5); square(&level, thing, 2, 6, 1, 33.3);
        ground_find();
        CHECK(sea_ground(a) && sea_ground(c), "a far tile is not ground");
        CHECK(sea_ground(first) && sea_ground(b), "a near tile beside far ones is not ground (%s)", own ? "each corner has its colour" : "one colour");
        CHECK(!sea_ground(sky) && !sea_ground(smoke) && !sea_ground(thing), "the sky, smoke, or a thing over the ground is taken for it");
        for (int t = 0; t < 2; t++) for (u32 k = 0; k < 6; k++, n++) sum += rep_verts[(t ? c : a)->first + k].r;
        CHECK(fabs(land_tint[0] - sum / n) < 1e-4 && (own || land_tint[1] == 89.0f), "the ground has the colour %.3f, not %.3f", land_tint[0], sum / n);
    }

    for (int k = 0; k < 40; k++) {                  /* a dive: only near tiles are in view */
        picture();
        if (k == 0) seen_by(dive);
        vk_draw *d = draw(5); square(&dive, d, 0, 0, 1, 0); square(&dive, d, 1, 1, 1, 0);
        ground_find();
        CHECK(sea_ground(d), "in a dive the ground is not seen (picture %d)", k);
    }
    for (int k = 0; k < 60; k++) {                  /* its camera was not read yet: for half a second it counts all the same */
        picture();
        vk_draw *d = draw(5); square(&next, d, 0, 0, 1, 0); square(&next, d, 1, 1, 1, 0);
        ground_find();
        CHECK(!!sea_ground(d) == (k < 29), "picture %d without a camera: %d", k, sea_ground(d));
    }
    seen_by(next);
    picture();
    vk_draw *d = draw(5); square(&next, d, 0, 0, 1, 0);
    ground_find();
    CHECK(sea_ground(d), "the ground is not seen again");

    for (int k = 0; k < 60; k++) {                  /* a hangar: looks like a tile, but no camera puts it on the map */
        picture();
        vk_draw *h = draw(5); square(&next, h, 0, 0, 1, 44.4); square(&next, h, 1, 0, 1, 21.7);
        ground_find();
        if (k > 30) CHECK(!sea_ground(h), "a hangar is taken for the ground");
    }
    picture();                                      /* the shadow of the clouds lies over it */
    d = draw(5); square(&next, d, 0, 0, 1, 44.4);
    vk_draw *shadow = draw(15); shadow->tex_rt = 2; shadow->depth = 2u; square(&next, shadow, 0, 0, 1, 44.4);
    ground_find();
    CHECK(sea_ground(d) && !sea_ground(shadow), "a tile under the shadow of clouds is not ground");
    if (failed) printf("%d checks failed\n", failed);
    else printf("ground tiles: ok\n");
    return failed != 0;
}
'''
compiler, env = compiler_environment()
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp/'test.c').write_text(code, encoding='utf-8')
    subprocess.run([compiler, '-std=gnu2x', '-O2', '-I'+str(root/'runtime/include'), str(tmp/'test.c'), str(root/'runtime/src/ps2_land.c'),
                    '-o', str(tmp/'test.exe'), '-lm'], check=True, env=env)
    subprocess.run([str(tmp/'test.exe')], check=True, env=env)
