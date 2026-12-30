#include "ps2_light.h"

#include <math.h>
#include <string.h>

#define SIDE PS2_LAND_PLACES
#define APART (1024.0f / 4.92f)         /* metres from one place to the next */
#define WIDE ((double)SIDE * 1024.0 / 4.92)     /* metres on a side of either map */

static float least(float a, float b) { return a < b ? a : b; }
static float most(float a, float b) { return a > b ? a : b; }
static float within(float v, float low, float high) { return least(most(v, low), high); }
static const float warm[3] = { 1.05f, 1.0f, 0.92f };      /* sunlight beside that of a blue sky, on the screen */
static float grey(const float c[3]) { return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2]; }
static u8 byte_of(float v) { return (u8)(within(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

static float at(const float *high, int x, int z) {      /* the outermost ones go on beyond the map */
    x = x < 0 ? 0 : x >= SIDE ? SIDE - 1 : x;
    z = z < 0 ? 0 : z >= SIDE ? SIDE - 1 : z;
    return high[z * SIDE + x];
}

float ps2_light_closed(const ps2_light_scene *s) {
    const float t = within(2.0f * s->cover - 1.0f, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/* How much of the sun a thick cloud holds back.  In dim light shadows are faint. */
static float held_back(const ps2_light_scene *s) { return 0.9f * (0.4f + 0.6f * within(grey(s->sun), 0.0f, 1.0f)); }

float ps2_light_bright(const float *bright) {
    double sum = 0.0;
    int i, n = 0;
    for (i = 0; i < SIDE * SIDE; i++) if (bright[i] >= 0.0f) { sum += bright[i]; n++; }
    return n > SIDE * SIDE / 200 ? (float)(sum / n) : 0.0f;
}

void ps2_light_land(const float *high, const float *bright, const float sun[3], u8 *map) {
    static float mean[2][SIDE * SIDE], lit[SIDE * SIDE];
    /* A sun close to the horizon leaves only the slopes that face it in the light.  The game's pictures of the ground do
       not go that far: they are as if it stood 20 degrees up at least. */
    const float flat = sqrtf(sun[0] * sun[0] + sun[1] * sun[1]), up = most(sun[2], 0.342f), side = sqrtf(1.0f - up * up);
    const float to[2] = { flat > 1e-4f ? sun[0] / flat : 0.0f, flat > 1e-4f ? sun[1] / flat : 0.0f }, rise = up / most(side, 0.02f);
    const float land = ps2_light_bright(bright);
    double qq = 0.0, q1 = 0.0, qy = 0.0, y1 = 0.0, n = 0.0;
    float top = 0.0f, add, painted = 0.0f;
    int x, z, k, size;
    for (k = 0; k < SIDE * SIDE; k++) top = most(top, high[k]);
    /* how much brighter the pictures are on slopes towards the sun: so much light is in them */
    for (z = 1; z < SIDE - 1; z++) for (x = 1; x < SIDE - 1; x++) {
        const float a = (high[z * SIDE + x + 1] - high[z * SIDE + x - 1]) / (2.0f * APART), b = (high[(z + 1) * SIDE + x] - high[(z - 1) * SIDE + x]) / (2.0f * APART);
        const float q = -(a * to[0] + b * to[1]), y = bright[z * SIDE + x];
        if (y < 0.0f || a * a + b * b < 0.0025f) continue;
        qq += q * q; q1 += q; qy += q * y; y1 += y; n += 1.0;
    }
    if (n > 300.0 && qq - q1 * q1 / n > 1e-6 * n && y1 > 0.0) painted = (float)((qy - q1 * y1 / n) / (qq - q1 * q1 / n) / (y1 / n));
    add = land > 0.0f ? within(1.0f - painted, 0.15f, 1.0f) : 1.0f;
    /* the mean height of 11 by 11 places: who lies below it sees less of the sky */
    for (z = 0; z < SIDE; z++) for (x = 0; x < SIDE; x++) for (mean[0][z * SIDE + x] = 0.0f, k = -5; k <= 5; k++) mean[0][z * SIDE + x] += at(high, x + k, z) / 11.0f;
    for (z = 0; z < SIDE; z++) for (x = 0; x < SIDE; x++) for (mean[1][z * SIDE + x] = 0.0f, k = -5; k <= 5; k++) mean[1][z * SIDE + x] += at(mean[0], x, z + k) / 11.0f;
    for (z = 0; z < SIDE; z++) for (x = 0; x < SIDE; x++) {
        const float h = high[z * SIDE + x], a = (at(high, x + 1, z) - at(high, x - 1, z)) / (2.0f * APART), b = (at(high, x, z + 1) - at(high, x, z - 1)) / (2.0f * APART);
        float faces = most(up - side * (a * to[0] + b * to[1]), 0.0f) / (sqrtf(1.0f + a * a + b * b) * up), hidden = 0.0f;
        for (k = 1; h + (float)k * APART * rise < top; k++) {      /* what stands in the way to the sun */
            const float px = (float)x + to[0] * (float)k, pz = (float)z + to[1] * (float)k, u = px - floorf(px), v = pz - floorf(pz);
            const int ix = (int)floorf(px), iz = (int)floorf(pz);
            const float there = (1.0f - v) * ((1.0f - u) * at(high, ix, iz) + u * at(high, ix + 1, iz)) + v * ((1.0f - u) * at(high, ix, iz + 1) + u * at(high, ix + 1, iz + 1));
            hidden = most(hidden, (there - h - (float)k * APART * rise) / (25.0f + 0.05f * (float)k * APART));
            if (hidden >= 1.0f) break;
        }
        lit[z * SIDE + x] = 1.0f + add * (least(faces, 2.0f) * (1.0f - least(hidden, 1.0f)) - 1.0f);
        map[2 * (z * SIDE + x) + 1] = byte_of(1.0f - add * within((mean[1][z * SIDE + x] - h) / 500.0f, 0.0f, 0.5f));
    }
    for (z = 0; z < SIDE; z++) for (x = 0; x < SIDE; x++)      /* the ground is made of flat triangles; their edges are not to be seen */
        map[2 * (z * SIDE + x)] = byte_of(0.5f * (0.4f * lit[z * SIDE + x] + 0.15f * (at(lit, x - 1, z) + at(lit, x + 1, z) + at(lit, x, z - 1) + at(lit, x, z + 1))));
    for (size = SIDE / 2; size > 0; size /= 2) {
        const u8 *of = map;
        map += 8 * size * size;
        for (z = 0; z < size; z++) for (x = 0; x < size; x++) for (k = 0; k < 2; k++) {
            const u8 *p = of + 2 * (2 * z * 2 * size + 2 * x) + k, *q = p + 4 * size;
            map[2 * (z * size + x) + k] = (u8)((p[0] + p[2] + q[0] + q[2] + 2) / 4);
        }
    }
}

void ps2_light_clouds(const ps2_light_scene *s, float lit[3], float dark[3]) {
    const float day = within(grey(s->sun), 0.0f, 1.0f), white = grey(lit);
    float sky[3], light;
    int k;
    for (k = 0; k < 3; k++) sky[k] = within(0.5f * (s->horizon[k] + s->high[k]), 0.02f, 1.0f);
    light = grey(sky);
    for (k = 0; k < 3; k++) {
        dark[k] = most(dark[k], 0.38f * day * white * (0.3f + 0.7f * sky[k] / light));
        lit[k] += 0.6f * day * (least(1.05f * white, 0.9f) * (0.8f + 0.2f * warm[k]) - lit[k]);
    }
}

float ps2_light_through(const ps2_light_scene *s, const float lit[3], const float dark[3]) {
    const float sky = 0.5f * (grey(s->horizon) + grey(s->high)), apart = most(grey(lit) - grey(dark), 0.02f);
    return ps2_light_closed(s) * within((sky - grey(dark)) / apart - 0.4f, 0.0f, 0.6f);        /* they are as bright as 0.4 of the way without */
}

void ps2_light_ice(const ps2_light_scene *s, float lit[3], float dark[3]) {
    int k;
    for (k = 0; k < 3; k++) {
        dark[k] = within(0.5f * (s->horizon[k] + s->high[k]), 0.02f, 1.0f);
        lit[k] = 0.9f * s->sun[k] + 0.3f * dark[k];
    }
    {
        const float over = most(most(lit[0], lit[1]), most(lit[2], 0.95f)) / 0.95f;     /* its colour stays as it is */
        for (k = 0; k < 3; k++) lit[k] /= over;
    }
}

void ps2_light_glow(const ps2_light_scene *s, float glow[4]) {
    memcpy(glow, s->sun, sizeof s->sun);
    glow[3] = within(grey(s->sun), 0.0f, 1.0f);
}

void ps2_light_craft(const ps2_light_scene *s, float sun[3], float above[3], float below[3]) {
    const float day = within(grey(s->sun), 0.0f, 1.0f), lost = 0.58f * held_back(s) * ps2_light_closed(s);      /* 0.58: craft_shade in gs.frag */
    int k;
    for (k = 0; k < 3; k++) {
        sun[k] *= 1.0f - 0.4f * day;
        above[k] = above[k] * (1.0f + 0.35f * day) + 0.7f * lost * sun[k];
        below[k] = below[k] * (1.0f + 0.25f * day) + 0.3f * lost * sun[k];
    }
}

void ps2_light_water(const ps2_light_scene *s, float deep[3]) {
    const float day = within(grey(s->sun), 0.0f, 1.0f), light = grey(deep);
    int k;
    if (deep[2] < 1.05f * deep[0]) return;                  /* it is muddy, or grey under a grey sky */
    for (k = 0; k < 3; k++) deep[k] = most(light + (1.0f + 1.5f * day) * (deep[k] - light), 0.25f * light);
}

void ps2_light_view(const ps2_light_scene *s, const ps2_cloud_camera *cam, const ps2_cloud_layer *layer, ps2_light_uniform *u) {
    const float up = s->way[2], high = within(up, 0.25f, 1.0f);
    float day, sky[3], sun[3], both, part;
    int k;
    memset(u, 0, sizeof *u);
    u->lens[0] = (float)(1.0 / cam->fx);
    u->lens[1] = (float)(1.0 / cam->fy);
    u->lens[2] = (float)cam->cx;
    u->lens[3] = (float)cam->cy;
    for (k = 0; k < 3; k++) {
        float *axis = k == 0 ? u->east : k == 1 ? u->north : u->up;
        axis[0] = (float)cam->right[k];
        axis[1] = (float)cam->down[k];
        axis[2] = (float)cam->ahead[k];
        u->to[0] += s->way[k] * (float)cam->right[k];
        u->to[1] += s->way[k] * (float)cam->down[k];
        u->to[2] += s->way[k] * (float)cam->ahead[k];
    }
    u->east[3] = (float)(cam->at[0] / WIDE + 0.5 + 0.5 / SIDE);
    u->north[3] = (float)(cam->at[1] / WIDE + 0.5 + 0.5 / SIDE);
    if (layer) {
        const double x = (cam->at[0] + layer->moved[0]) / WIDE + 0.5, y = 0.5 - (cam->at[1] + layer->moved[1]) / WIDE;
        u->cast[0] = (float)(x - floor(x));
        u->cast[1] = (float)(y - floor(y));
        u->cast[2] = (float)(1.0 / WIDE);
        u->cast[3] = layer->any ? held_back(s) : held_back(s) * 5.0f / 9.0f;
        u->to[3] = layer->any ? 1.0f : 0.0f;
        u->slant[0] = s->way[0] / high;
        u->slant[1] = s->way[1] / high;
        u->slant[2] = (float)(layer->middle - cam->at[2]);
        u->slant[3] = (float)(0.5 * (layer->high + layer->low));
    }
    /* The sun is strong where the sky is clear.  What reaches the shade comes from the sky, and has its colour. */
    day = within(grey(s->sun), 0.0f, 1.0f);
    for (k = 0; k < 3; k++) {
        sky[k] = 0.7f * (s->all[k] + 0.5f * s->second[k]);
        sun[k] = s->sun[k] * high * warm[k] * warm[k];
    }
    if (s->sky) {
        float blue[3], light;
        for (k = 0; k < 3; k++) blue[k] = powf(within(0.5f * (s->horizon[k] + s->high[k]), 0.02f, 1.0f), 1.6f);
        light = grey(blue);
        for (k = 0; k < 3; k++) sky[k] = grey(sky) * within(blue[k] / light, 0.5f, 2.0f);
    }
    both = grey(sun) + grey(sky);
    if (!(both > 0.01f)) both = 0.01f;
    for (k = 0; k < 3; k++) {
        u->sunny[k] = sun[k] / both;
        u->shady[k] = sky[k] / both;
    }
    if (layer && layer->any) {
        const float lost = ps2_light_closed(s) * s->cover * u->cast[3];
        for (k = 0; k < 3; k++) {
            u->shady[k] += lost * u->sunny[k];
            u->sunny[k] *= 1.0f - 0.5f * lost;          /* so that where it breaks through is not dazzling */
        }
        u->shady[3] = ps2_light_closed(s);
    }
    part = s->land > 0.0f ? within(sqrtf(0.42f / s->land), 0.85f, 1.35f) : 1.2f;
    u->sunny[3] = 1.0f + (part * part - 1.0f) * day;
    ps2_light_glow(s, u->glow);
    u->tone[0] = 0.45f * day;
    u->tone[1] = 0.10f + 0.30f * day;
    u->tone[2] = 1.0f;
    for (k = 0; k < 3; k++) u->white[k] = 1.0f;
    if (s->sky) {
        float all[3];
        for (k = 0; k < 3; k++) all[k] = s->horizon[k] + s->high[k];
        if (all[1] > all[0] && all[1] > all[2]) for (k = 0; k < 3; k++) u->white[k] = powf(within(grey(all) / most(all[k], 0.01f), 0.8f, 1.25f), 0.7f);
    }
}
