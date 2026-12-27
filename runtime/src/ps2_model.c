/* The models that the game gives to VU1: see ps2_model.h. */
#include "ps2_model.h"

#include <math.h>
#include <string.h>

ps2_model_list *ps2_model_rec;
u32 ps2_model_now;

/* The game's two programs for models take the same input, in quadwords from TOP on:
     0..3    row vector times matrix = place on the screen, w = distance ahead
     8..10   the model's axes in the world
     22      GIF tag of an unclipped strip: textured, shaded, with ST, RGBAQ and XYZF2
     23      how many corners
     32..    four for each corner: S T Q in 4.12, colour, place, normal in 4.12 */
enum { PLACE = 0, TURN = 8, TAG = 22, COUNT = 23, CORNER = 32, MOST = 80 };

void ps2_model_strip_begin(const u8 *mem, u32 size, u32 top) {
    ps2_model_list *l = ps2_model_rec;
    const u8 *at = mem + (size_t)top * 16u;
    const u32 *tag = (const u32 *)(at + TAG * 16u);
    ps2_model *m;
    ps2_model_strip *s;
    u32 n, k, c;
    ps2_model_now = 0;
    if (!l || !mem || (size_t)(top + CORNER) * 16u > size) return;
    n = *(const u32 *)(at + COUNT * 16u);
    if (tag[2] != 0x412u || tag[1] >> 28 != 3u || (tag[1] >> 15 & 0x1Fu) != 0x1Cu) return;
    if (n < 3u || n > MOST || (size_t)(top + CORNER + 4u * n) * 16u > size) return;
    if (l->strips >= PS2_MODEL_STRIPS || l->corners + n > PS2_MODEL_CORNERS) return;
    m = l->models ? &l->model[l->models - 1u] : NULL;
    if (!m || memcmp(m->place, at + PLACE * 16u, sizeof m->place)) {
        const float *ahead = (const float *)(at + (PLACE + 3u) * 16u) + 3;
        if (l->models >= PS2_MODEL_MOST || !(*ahead < PS2_MODEL_FAR && *ahead > -PS2_MODEL_FAR)) return;
        m = &l->model[l->models++];
        memcpy(m->place, at + PLACE * 16u, sizeof m->place);
        for (k = 0; k < 3u; k++) memcpy(m->turn[k], at + (TURN + k) * 16u, sizeof m->turn[k]);
        m->first = l->strips;
        m->count = 0;
    }
    s = &l->strip[l->strips++];
    m->count++;
    s->first = l->corners;
    s->count = n;
    s->model = l->models - 1u;
    s->draw = 0;
    for (k = 0; k < n; k++) {
        const u32 *q = (const u32 *)(at + (CORNER + 4u * k) * 16u);
        ps2_model_corner *o = &l->corner[l->corners++];
        o->s = (float)(s16)q[0] / 4096.0f;
        o->t = (float)(s16)q[1] / 4096.0f;
        for (c = 0; c < 4u; c++) o->rgba[c] = (u8)q[4u + c];
        memcpy(o->at, q + 8, sizeof o->at);
        for (c = 0; c < 3u; c++) o->normal[c] = (float)(s16)q[12u + c] / 4096.0f;
    }
    ps2_model_now = l->strips;
}

void ps2_model_drawn(u32 draw, u32 first, u32 count) {
    ps2_model_list *l = ps2_model_rec;
    ps2_model_strip *s;
    ps2_model_range *r;
    if (!l || !ps2_model_now) return;
    s = &l->strip[ps2_model_now - 1u];
    if (!s->draw) s->draw = draw + 1u;
    r = l->ranges ? &l->range[l->ranges - 1u] : NULL;
    if (r && r->model == s->model && r->first + r->count == first) { r->count += count; return; }
    if (l->ranges >= PS2_MODEL_STRIPS * 2u) return;
    r = &l->range[l->ranges++];
    r->first = first;
    r->count = count;
    r->model = s->model;
}
