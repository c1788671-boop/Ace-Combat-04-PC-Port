"""The copy that brings a picture to the screen, run on the actual functions: at every internal resolution its first
columns and rows show what the game has drawn, not what lies before the edge of its view.  And a film, which comes in
strips: they join as smoothly as the filter smooths inside each of them."""
from pathlib import Path
import subprocess
import tempfile
from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
gs = (root/'runtime/src/ps2_gs.c').read_text(encoding='utf-8')
video = (root/'runtime/src/ps2_video.c').read_text(encoding='utf-8')
def between(text, start, end):
    return text[text.index(start):text.index(end, text.index(start))]

code = r'''
#include "ps2_vk.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
'''
code += between(video, 'typedef struct {\n    u32 seq;', '/* a texture\'s replacement from')
code += between(gs, 'static int sprite_clamp_axis(', 'static u32 sprite_round_axis(')
code += r'''
#define VK_MAX_DRAWS 48
static vk_draw rep_draws[VK_MAX_DRAWS];
static ps2_vk_vertex rep_verts[256], out[256];
static u32 rep_ndraws, rep_nverts, rt_scale;
'''
code += between(video, 'static void snap_sprite_rows(', '/* The PS2 takes a pixel at its middle')
code += between(video, 'static int cover_first_half(', "/* Called after this frame's fence")
code += r'''
static int failed;
#define CHECK(ok, ...) do { if (!(ok)) { if (failed++ < 12) { printf(__VA_ARGS__); printf("\n"); } } } while (0)

/* a sprite as vk_sprite() leaves it: its columns lie on the game's pixels, its rows do not yet */
static void sprite(float x0, float x1, float y1, float s0, float s1, float t1, const ps2_vk_state *st) {
    ps2_vk_vertex q[4] = {0};
    u32 u = 0, v = 0;
    q[0].x = x0; q[0].y = 0.5f; q[0].s = s0; q[2].x = x1; q[2].y = y1 + 0.5f; q[2].s = s1; q[2].t = t1;
    q[1] = q[0]; q[1].x = x1; q[1].s = s1; q[3] = q[2]; q[3].x = x0; q[3].s = s0;
    CHECK(sprite_clamp_axis(q[0].x, q[2].x, q[0].s, q[2].s, &u) && sprite_clamp_axis(q[0].y, q[2].y, q[0].t, q[2].t, &v), "a sprite without a pixel");
    u = sprite_join_strips(st, &q[0], &q[2], u);
    for (int i = 0; i < 6; i++) {
        ps2_vk_vertex *o = &rep_verts[rep_nverts++];
        *o = q[(int[]){ 0, 1, 2, 0, 2, 3 }[i]];
        o->round_uv = PS2_VK_RUV_SPRITE | PS2_VK_RUV_CLAMP; o->clamp_u = u; o->clamp_v = v;
    }
}

static vk_draw *draw(int source, int self) {
    vk_draw *d = &rep_draws[rep_ndraws++];
    memset(d, 0, sizeof *d);
    d->topology = PS2_VK_TRIANGLES; d->first = rep_nverts; d->tex_rt = (u16)source; d->tex_self = (u8)self;
    d->fb_w = 512; d->scissor[1] = 511; d->scissor[3] = 447;
    return d;
}

static void whole_picture(int self) {
    ps2_vk_state st = {0};
    vk_draw *d = draw(2, self);
    st.tex_rt = 2; st.fb_w = 512; st.fb_h = 448;
    for (int k = 0; k < 8; k++) sprite(64.0f * k, 64.0f * (k + 1), 448, 64.0f * k, 64.0f * (k + 1), 448, &st);
    d->count = rep_nverts - d->first;
}

/* where in the other picture the shader looks for a place in this one */
static void looks(double x, double y, double *u, double *v) {
    for (u32 k = 0; k < 48; k += 6) {
        const ps2_vk_vertex *a = &out[k], *b = &out[k + 2];
        if (x < a->x || x >= b->x || y < a->y || y >= b->y) continue;
        *u = a->s + (x - a->x) * (b->s - a->s) / (b->x - a->x);
        *v = a->t + (y - a->y) * (b->t - a->t) / (b->y - a->y);
        *u = fmin(fmax(*u, (s16)a->clamp_u / 16.0), (s16)(a->clamp_u >> 16) / 16.0);
        *v = fmin(fmax(*v, (s16)a->clamp_v / 16.0), (s16)(a->clamp_v >> 16) / 16.0);
        return;
    }
    CHECK(0, "nothing is drawn at %.4f, %.4f", x, y);
    *u = *v = -1;
}

/* 40 strips of a film, each a picture of its own */
static void film(void) {
    ps2_vk_state st = {0};
    rep_ndraws = rep_nverts = 0;
    for (int k = 0; k < 40; k++) {
        vk_draw *d = draw(0, 0);
        d->tex = (u16)k; d->blend = 0x144; d->frag_flags = 1u << 25; d->fb_w = 640; d->scissor[1] = 639; d->count = 6;
        sprite(16.0f * k, 16.0f * (k + 1), 448, -0.5f, 15.5f, 448, &st);
        for (u32 i = d->first; i < rep_nverts; i++) { rep_verts[i].a = 128; rep_verts[i].q = 1; }
    }
}

/* what they leave of a picture whose columns are 0, 1, 2 ... from left to right, one drawn over the other as in gs.frag */
static double film_at(double x) {
    double seen = -1;
    for (u32 i = 0; i < rep_ndraws; i++) {
        const ps2_vk_vertex *a = &out[rep_draws[i].first], *b = a + 2;
        double s, u, on;
        if (x < a->x || x >= b->x) continue;
        s = a->s + (x - a->x) * (b->s - a->s) / (b->x - a->x);
        u = fmin(fmax(fmin(fmax(s, (s16)a->clamp_u / 16.0), (s16)(a->clamp_u >> 16) / 16.0) - 0.5, 0), 15);
        on = film_joined[i] ? fmin(fmax(s + 0.5, 0), 1) : 1;
        CHECK(on == 1 || seen >= 0, "nothing lies below strip %u at %.4f", i, x);
        seen = (seen < 0 ? 0 : seen * (1 - on)) + on * (16 * i + u);
    }
    return seen;
}

static int found;
static void hand_over(void) {
    memcpy(out, rep_verts, sizeof out);
    snap_sprite_rows(out);
    found = cover_first_half(out);
    join_film(out);
}

int main(void) {
    for (rt_scale = 2; rt_scale <= 8; rt_scale++) for (int split = 0; split < 2; split++) {
        const double s = rt_scale, covered = (ceil(0.875 * s - 0.5) + 0.5) / s;     /* the middle of the first column where even the ground right before the camera is drawn */
        double u, v;
        rep_ndraws = rep_nverts = 0;
        whole_picture(0);
        if (split) { vk_draw *d = draw(0, 0); d->depth = 4u; d->scissor[0] = 256; }        /* something solid of the second player's */
        hand_over();
        CHECK(found, "%ux: the copy of a whole picture is not seen", rt_scale);
        for (u32 i = 0; i < 512 * rt_scale; i++) {
            const double x = (i + 0.5) / s, from = split && x >= 256 ? 256 : 0;
            looks(x, 200, &u, &v);
            CHECK(u >= from + 0.875 - 1e-4, "%ux%s: column %u looks at %.4f, which the game leaves out", rt_scale, split ? ", split" : "", i, u);
            CHECK(fabs(u - fmin(fmax(x, from + covered), 511.5)) < 0.05, "%ux%s: column %u looks at %.4f", rt_scale, split ? ", split" : "", i, u);
        }
        for (u32 i = 0; i < 448 * rt_scale; i++) {
            const double y = (i + 0.5) / s;
            looks(100, y, &u, &v);
            CHECK(v >= 0.875 - 1e-4, "%ux: row %u looks at %.4f, which the game leaves out", rt_scale, i, v);
            CHECK(fabs(v - fmin(fmax(y - 0.5, covered), 447)) < 0.05, "%ux: row %u looks at %.4f", rt_scale, i, v);
        }
        /* and all those that only repeat the next one are left out on the screen, and no other */
        u32 n[4], is[4] = { 0 };
        const u32 wide = 512 * rt_scale, high = 448 * rt_scale;
        double u2, v2;
        edges_repeated(rt_scale, n);
#define SAME(x, y, x2, y2) (looks((x + 0.5) / s, (y + 0.5) / s, &u, &v), looks((x2 + 0.5) / s, (y2 + 0.5) / s, &u2, &v2), fabs(u - u2) + fabs(v - v2) < 0.3 / s)
        while (SAME(is[0], 99.0, is[0] + 1.0, 99.0)) is[0]++;
        while (SAME(300.0, is[1], 300.0, is[1] + 1.0)) is[1]++;
        while (SAME(wide - 1.0 - is[2], 99.0, wide - 2.0 - is[2], 99.0)) is[2]++;
        while (SAME(300.0, high - 1.0 - is[3], 300.0, high - 2.0 - is[3])) is[3]++;
        for (int k = 0; k < 4; k++) CHECK(n[k] == is[k], "%ux: %u columns or rows at edge %d repeat the next one, not %u", rt_scale, is[k], k, n[k]);
    }
    /* anything else that reads a picture stays as it is: the picture itself, a part of it, one of another size */
    for (rt_scale = 2; rt_scale <= 8; rt_scale += 2) {
        static ps2_vk_vertex as_before[256];
        ps2_vk_state st = {0};
        vk_draw *d;
        rep_ndraws = rep_nverts = 0;
        whole_picture(1);
        st.tex_rt = 2; st.fb_w = 512; st.fb_h = 448;
        d = draw(2, 0); sprite(0, 64, 128, 0, 64, 128, &st); d->count = 6;
        d = draw(2, 0); sprite(0, 512, 448, 0, 256, 224, &st); d->count = 6;
        d = draw(0, 0); sprite(0, 512, 448, 0, 512, 448, &st); d->count = 6;
        memcpy(as_before, rep_verts, sizeof as_before);
        snap_sprite_rows(as_before);
        hand_over();
        CHECK(!memcmp(as_before, out, sizeof out) && !found, "%ux: a draw that is no copy of a whole picture was changed", rt_scale);
    }
    /* its columns lie half a texel to the right, as the filter looks half a texel to the left */
    for (rt_scale = 2; rt_scale <= 8; rt_scale++) {
        static ps2_vk_vertex as_before[256];
        film();
        hand_over();
        for (u32 i = 0; i < 640 * rt_scale; i++) {
            const double x = (i + 0.5) / rt_scale;
            CHECK(fabs(film_at(x) - fmin(fmax(x - 1, 0), 638.5)) < 1e-3, "film at %ux: %.4f in column %u", rt_scale, film_at(x), i);
        }
        for (int k = 0; k < 3; k++) {       /* what is no such strip stays as it is: letters out of one picture, strips with a gap, and one that is not smoothed */
            film();
            for (u32 i = 0; i < rep_ndraws; i++) {
                if (k == 0) rep_draws[i].tex = 7;
                if (k == 1) for (int j = 0; j < 6; j++) rep_verts[rep_draws[i].first + j].x += (float)i;
                if (k == 2) rep_draws[i].frag_flags |= 1u << 19;
            }
            memcpy(as_before, rep_verts, sizeof as_before);
            snap_sprite_rows(as_before);
            hand_over();
            CHECK(!memcmp(as_before, out, sizeof out), "%ux: strips that do not belong together were joined (%d)", rt_scale, k);
        }
    }
    if (failed) printf("%d checks failed\n", failed);
    else printf("picture edges: ok\n");
    return failed != 0;
}
'''
compiler, env = compiler_environment()
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp/'test.c').write_text(code, encoding='utf-8')
    subprocess.run([compiler, '-std=gnu2x', '-O2', '-I'+str(root/'runtime/include'), str(tmp/'test.c'),
                    '-o', str(tmp/'test.exe'), '-lm'], check=True, env=env)
    subprocess.run([str(tmp/'test.exe')], check=True, env=env)
