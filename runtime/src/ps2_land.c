#include "ps2_land.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RAM (32u << 20)
#define MAP 0x410694u           /* holds where the map is */
#define UNITS 4.92              /* game units in a metre */
#define TILE (2048.0 / UNITS)   /* metres on a side */
#define STEP (80.0 / UNITS)     /* metres in a step of height */

static u32 word(const u8 *ram, u32 at) {
    u32 v;
    memcpy(&v, ram + (at & (RAM - 4u)), sizeof v);
    return v;
}

/* The tables of the map; each is `size` bytes long. */
typedef struct { u32 blocks, heights, groups, tiles, pictures, colours; } tables;

static u32 table(const u8 *ram, u32 at, u32 size) {
    u32 v = word(ram, at) & 0x1FFFFFFFu;
    return v >= 0x100000u && v + size <= RAM && !(v & 1u) ? v : 0u;
}

static int find(const u8 *ram, tables *t) {
    u32 o = word(ram, MAP) & 0x1FFFFFFFu;
    if (o < 0x100000u || o + 0x200u > RAM || (o & 3u)) return 0;
    t->blocks = table(ram, o + 0x08u, 256);         /* 16 x 16 blocks: which heights */
    t->heights = table(ram, o + 0x0Cu, 1024);       /* 32 x 32 for a block, two on a side of a tile */
    t->groups = table(ram, o + 0x1Cu, 256);         /* 16 x 16 blocks: which tiles */
    t->tiles = table(ram, o + 0x20u, 512);          /* 16 x 16 for a block */
    t->pictures = table(ram, o + 0x2Cu, 4);         /* addresses of the pictures with 16 x 16 texels */
    t->colours = table(ram, o + 0x34u, 1024);       /* 256 of them, in the order the GS wants */
    return t->blocks && t->heights && t->groups && t->tiles && t->pictures && t->colours;
}

static u64 mix(u64 h, const u8 *p, u32 n) {
    u64 v;
    for (; n >= 8u; n -= 8u, p += 8) {
        memcpy(&v, p, 8);
        h = (h ^ v) * 0x9E3779B97F4A7C15u;
        h ^= h >> 29;
    }
    return h;
}

u64 ps2_land_sign(const u8 *ram) {
    tables t;
    u64 h = 1u;
    u32 i;
    if (!ram || !find(ram, &t)) return 0;
    h = mix(h, (const u8 *)&t, sizeof t);
    h = mix(h, ram + t.blocks, 256);
    h = mix(h, ram + t.groups, 256);
    h = mix(h, ram + t.colours, 1024);
    for (i = 0; i < 256u; i += 17u) {               /* and a look into some of the blocks */
        u32 a = t.heights + ram[t.blocks + i] * 1024u, b = t.tiles + ram[t.groups + i] * 512u;
        if (a + 1024u <= RAM) h = mix(h, ram + a + 480u, 64);
        if (b + 512u <= RAM) h = mix(h, ram + b + 224u, 64);
    }
    return h ? h : 1u;
}

double ps2_land_far(const u8 *ram) {
    tables t;
    float far;
    if (!ram || !find(ram, &t)) return 0.0;
    memcpy(&far, ram + (word(ram, MAP) & 0x1FFFFFFFu) + 0xA4u, sizeof far);
    return far >= 8192.0f && far <= 400000.0f ? far : 0.0;
}

/* Beyond the map its outermost blocks are repeated. */
static u32 inside(s32 t) {
    return t < 0 ? (u32)(t & 15) : t > 255 ? (u32)(t & 15) + 240u : (u32)t;
}

static u32 half_high(const u8 *ram, const tables *t, s32 x, s32 z) {        /* x, z: in halves of a tile */
    u32 tx = inside(x >> 1), tz = inside(z >> 1);
    u32 a = t->heights + ram[t->blocks + (tx >> 4) + (tz >> 4) * 16u] * 1024u + (tx & 15u) * 2u + (x & 1) + ((tz & 15u) * 2u + (z & 1)) * 32u;
    return a < RAM ? ram[a] : 0u;
}
static u32 high(const u8 *ram, const tables *t, s32 x, s32 z) { return half_high(ram, t, 2 * x, 2 * z); }      /* at the corner of a tile */

/* A colour of the palette, which is stored with bits 3 and 4 of the number swapped. */
static const u8 *colour(const u8 *ram, const tables *t, u32 c) {
    return ram + t->colours + ((c & ~0x18u) | (c & 8u) << 1 | (c & 16u) >> 1) * 4u;
}

#define WATER 94u               /* with more alpha there is more land than water (land.frag); the sea has 64, in one mission 75 */

static int has_land(const u8 *ram, const tables *t, u32 from) {
    u32 k;
    for (k = 0; k < PS2_LAND_TEXELS * PS2_LAND_TEXELS; k++)
        if (colour(ram, t, ram[from + k])[3] > WATER) return 1;
    return 0;
}

static void paint(const u8 *ram, const tables *t, u32 from, u8 *to) {
    u32 k;
    for (k = 0; k < PS2_LAND_TEXELS * PS2_LAND_TEXELS; k++, to += 4) {
        const u8 *rgba = colour(ram, t, ram[from + k]);
        memcpy(to, rgba, 3);
        to[3] = rgba[3] > 127u ? 255u : (u8)(2u * rgba[3]);
    }
}

int ps2_land_read(const u8 *ram, ps2_land *land) {
    static s16 layer_of[PS2_LAND_LAYERS];           /* or -1 */
    static u8 dry[PS2_LAND_LAYERS];                 /* 1: has land, 2: only water */
    tables t;
    u32 bx, bz, k;
    s32 x, z;
    land->tiles = land->layers = 0;
    memset(land->block, 0, sizeof land->block);
    if (!ram || !find(ram, &t)) return 0;
    if (!land->tile) land->tile = malloc((size_t)PS2_LAND_BLOCKS * PS2_LAND_BLOCK * PS2_LAND_BLOCK * sizeof *land->tile);
    if (!land->texels) land->texels = malloc((size_t)PS2_LAND_LAYERS * PS2_LAND_TEXELS * PS2_LAND_TEXELS * 4u);
    if (!land->tile || !land->texels) return 0;
    memset(layer_of, 0xFF, sizeof layer_of);
    memset(dry, 0, sizeof dry);
    for (bz = 0; bz < PS2_LAND_ROW; bz++) for (bx = 0; bx < PS2_LAND_ROW; bx++) {
        ps2_land_block *b = &land->block[bx + bz * PS2_LAND_ROW];
        s32 x0 = (s32)(bx * PS2_LAND_BLOCK) - PS2_LAND_BESIDE, z0 = (s32)(bz * PS2_LAND_BLOCK) - PS2_LAND_BESIDE;
        b->first = land->tiles;
        for (z = z0; z < z0 + PS2_LAND_BLOCK; z++) for (x = x0; x < x0 + PS2_LAND_BLOCK; x++) {
            ps2_land_tile *l = &land->tile[land->tiles];
            u32 tx = inside(x), tz = inside(z), at, id, from, any = 0;
            u16 entry;
            at = t.tiles + ram[t.groups + (tx >> 4) + (tz >> 4) * 16u] * 512u + ((tx & 15u) + (tz & 15u) * 16u) * 2u;
            if (at + 2u > RAM) return 0;
            memcpy(&entry, ram + at, 2);
            id = entry & 0x3FFu;
            from = word(ram, t.pictures + id * 4u) & 0x1FFFFFFFu;
            if (from < 0x100000u || from + PS2_LAND_TEXELS * PS2_LAND_TEXELS > RAM) return 0;
            for (k = 0; k < 4u; k++) {
                l->high[k] = (u8)high(ram, &t, x + (s32)(k & 1u), z + (s32)(k >> 1));
                any |= l->high[k];
            }
            if (!dry[id]) dry[id] = has_land(ram, &t, from) ? 1 : 2;
            if (!any && dry[id] == 2) continue;     /* the sea is drawn as one piece */
            if (layer_of[id] < 0) {
                paint(ram, &t, from, land->texels + (size_t)land->layers * PS2_LAND_TEXELS * PS2_LAND_TEXELS * 4u);
                layer_of[id] = (s16)land->layers++;
            }
            for (k = 0; k < 4u; k++) if (l->high[k] > b->top) b->top = l->high[k];
            l->x = (s16)x;
            l->z = (s16)z;
            l->layer = (u16)layer_of[id];
            l->turned = (u16)(entry >> 10 & 3u);
            land->tiles++;
        }
        b->count = land->tiles - b->first;
    }
    return 1;
}

void ps2_land_halve(const u8 *from, u32 side, u32 layers, u8 *to) {
    u32 l, x, y, c;
    for (l = 0; l < layers; l++, from += 4u * side * side)
        for (y = 0; y < side; y += 2u) for (x = 0; x < side; x += 2u) for (c = 0; c < 4u; c++) {
            const u8 *a = from + 4u * (x + y * side) + c, *b = a + 4u * side;
            *to++ = (u8)((a[0] + a[4] + b[0] + b[4] + 2u) / 4u);
        }
}

u32 ps2_land_view(const ps2_land *land, const ps2_cloud_camera *cam, float w, float h, double from, u16 *list) {
    const double side[2] = { fmax(cam->cx, w - cam->cx) / cam->fx, fmax(cam->cy, h - cam->cy) / cam->fy };
    const double half = 0.5 * PS2_LAND_BLOCK * TILE;
    u32 i, n = 0;
    int k;
    for (i = 0; i < PS2_LAND_BLOCKS; i++) {
        const ps2_land_block *b = &land->block[i];
        double top = 0.5 * b->top * STEP, r, v[3], ahead, off;
        if (!b->count) continue;
        r = sqrt(2.0 * half * half + top * top);
        v[0] = ((double)(i % PS2_LAND_ROW * PS2_LAND_BLOCK) - PS2_LAND_BESIDE - PS2_LAND_SIDE / 2) * TILE + half - cam->at[0];
        v[1] = ((double)(i / PS2_LAND_ROW * PS2_LAND_BLOCK) - PS2_LAND_BESIDE - PS2_LAND_SIDE / 2) * TILE + half - cam->at[1];
        v[2] = top - cam->at[2];
        ahead = v[0] * cam->ahead[0] + v[1] * cam->ahead[1] + v[2] * cam->ahead[2];
        if (ahead + r < from) continue;
        for (k = 0; k < 2; k++) {
            const double *a = k ? cam->down : cam->right;
            off = fabs(v[0] * a[0] + v[1] * a[1] + v[2] * a[2]) - side[k] * ahead;
            if (off > r * sqrt(1.0 + side[k] * side[k])) break;
        }
        if (k == 2) list[n++] = (u16)i;
    }
    return n;
}

int ps2_land_settle(const ps2_cloud_camera *cam, float *x, float *y, float q) {
    static const double grid[3] = { 1024.0, 1024.0, 80.0 };
    double far = 1.0 / q, a = (*x - cam->cx) / cam->fx, b = (*y - cam->cy) / cam->fy, v[3], ahead, to[2];
    int k;
    for (k = 0; k < 3; k++) {
        double at = cam->at[k] * UNITS + (cam->right[k] * a + cam->down[k] * b + cam->ahead[k]) * far;
        v[k] = floor(at / grid[k] + 0.5) * grid[k] - cam->at[k] * UNITS;
    }
    ahead = v[0] * cam->ahead[0] + v[1] * cam->ahead[1] + v[2] * cam->ahead[2];
    if (!(ahead > 1.0)) return 0;
    to[0] = cam->cx + cam->fx * (v[0] * cam->right[0] + v[1] * cam->right[1] + v[2] * cam->right[2]) / ahead;
    to[1] = cam->cy + cam->fy * (v[0] * cam->down[0] + v[1] * cam->down[1] + v[2] * cam->down[2]) / ahead;
    if (!(fabs(to[0] - *x) < 0.1 && fabs(to[1] - *y) < 0.1 && fabs(ahead * q - 1.0) < 0.001)) return 0;
    *x = (float)to[0];
    *y = (float)to[1];
    return 1;
}

int ps2_land_shape(const u8 *ram, float *high, float *bright) {
    static float quarter[PS2_LAND_LAYERS][4];       /* of each picture; brighter than 1: not known yet */
    tables t;
    s32 x, z;
    u32 i, k;
    if (!ram || !find(ram, &t)) return 0;
    for (i = 0; i < PS2_LAND_LAYERS; i++) quarter[i][0] = 2.0f;
    for (z = 0; z < PS2_LAND_PLACES; z++) for (x = 0; x < PS2_LAND_PLACES; x++) {
        const u32 tx = (u32)x >> 1, tz = (u32)z >> 1;
        const u32 to = t.tiles + ram[t.groups + (tx >> 4) + (tz >> 4) * 16u] * 512u + ((tx & 15u) + (tz & 15u) * 16u) * 2u;
        u32 from, id;
        u16 entry;
        if (to + 2u > RAM) return 0;
        memcpy(&entry, ram + to, 2);
        id = entry & 0x3FFu;
        if (quarter[id][0] > 1.0f) {
            float sum[4] = { 0, 0, 0, 0 }, dry[4] = { 0, 0, 0, 0 };
            from = word(ram, t.pictures + id * 4u) & 0x1FFFFFFFu;
            if (from < 0x100000u || from + PS2_LAND_TEXELS * PS2_LAND_TEXELS > RAM) return 0;
            for (k = 0; k < PS2_LAND_TEXELS * PS2_LAND_TEXELS; k++) {
                const u8 *rgba = colour(ram, &t, ram[from + k]);
                const u32 q = (k % PS2_LAND_TEXELS) / (PS2_LAND_TEXELS / 2u) + 2u * (k / PS2_LAND_TEXELS / (PS2_LAND_TEXELS / 2u));
                if (rgba[3] <= WATER) continue;
                sum[q] += (0.2126f * rgba[0] + 0.7152f * rgba[1] + 0.0722f * rgba[2]) / 255.0f;
                dry[q] += 1.0f;
            }
            for (k = 0; k < 4u; k++) quarter[id][k] = dry[k] > PS2_LAND_TEXELS * PS2_LAND_TEXELS / 8u ? sum[k] / dry[k] : -1.0f;
        }
        high[z * PS2_LAND_PLACES + x] = (float)(STEP * half_high(ram, &t, x, z));
        bright[z * PS2_LAND_PLACES + x] = quarter[id][(((u32)x ^ entry >> 10) & 1u) + 2u * (((u32)z ^ entry >> 11) & 1u)];
    }
    return 1;
}

/* Close by the game draws four squares for each tile and cuts each from the middle of the tile to its corner. */
int ps2_land_at(const u8 *ram, double east, double north, ps2_land_spot *s) {
    const double x = east / (0.5 * TILE) + PS2_LAND_SIDE, z = north / (0.5 * TILE) + PS2_LAND_SIDE;       /* in halves of a tile */
    double u, v, h[4], a, b, size;
    float sum[3] = { 0, 0, 0 };
    tables t;
    s32 hx, hz, px, pz, i, j;
    u32 tx, tz, at, from, k, land = 0;
    u16 entry;
    int c;
    if (!ram || !(fabs(x) < 1e6 && fabs(z) < 1e6) || !find(ram, &t)) return 0;
    hx = (s32)floor(x);
    hz = (s32)floor(z);
    u = x - hx;
    v = z - hz;
    for (k = 0; k < 4u; k++) h[k] = STEP * half_high(ram, &t, hx + (s32)(k & 1u), hz + (s32)(k >> 1));
    if ((hx + hz) & 1) {        /* cut from x+1 z to x z+1 */
        const int beyond = u + v > 1.0;
        a = beyond ? h[3] - h[2] : h[1] - h[0];
        b = beyond ? h[3] - h[1] : h[2] - h[0];
        s->high = (float)(beyond ? h[3] - a * (1.0 - u) - b * (1.0 - v) : h[0] + a * u + b * v);
    } else {                    /* from x z to x+1 z+1 */
        a = u > v ? h[1] - h[0] : h[3] - h[2];
        b = u > v ? h[3] - h[1] : h[2] - h[0];
        s->high = (float)(h[0] + a * u + b * v);
    }
    size = sqrt(a * a + b * b + 0.25 * TILE * TILE);
    s->way[0] = (float)(-a / size);
    s->way[1] = (float)(-b / size);
    s->way[2] = (float)(0.5 * TILE / size);

    tx = inside(hx >> 1);
    tz = inside(hz >> 1);
    at = t.tiles + ram[t.groups + (tx >> 4) + (tz >> 4) * 16u] * 512u + ((tx & 15u) + (tz & 15u) * 16u) * 2u;
    if (at + 2u > RAM) return 0;
    memcpy(&entry, ram + at, 2);
    from = word(ram, t.pictures + (entry & 0x3FFu) * 4u) & 0x1FFFFFFFu;
    if (from < 0x100000u || from + PS2_LAND_TEXELS * PS2_LAND_TEXELS > RAM) return 0;
    px = (s32)(((hx & 1) + u) * 0.5 * PS2_LAND_TEXELS);
    pz = (s32)(((hz & 1) + v) * 0.5 * PS2_LAND_TEXELS);
    if (entry & 0x400u) px = PS2_LAND_TEXELS - 1 - px;
    if (entry & 0x800u) pz = PS2_LAND_TEXELS - 1 - pz;
    s->water = colour(ram, &t, ram[from + (u32)px + (u32)pz * PS2_LAND_TEXELS])[3] <= WATER;
    for (j = pz - 1; j <= pz + 1; j++) for (i = px - 1; i <= px + 1; i++) if (i >= 0 && j >= 0 && i < PS2_LAND_TEXELS && j < PS2_LAND_TEXELS) {
        const u8 *rgba = colour(ram, &t, ram[from + (u32)i + (u32)j * PS2_LAND_TEXELS]);
        if (!s->water && rgba[3] <= WATER) continue;
        for (c = 0; c < 3; c++) sum[c] += rgba[c] / 255.0f;
        land++;
    }
    for (c = 0; c < 3; c++) s->colour[c] = sum[c] / (float)land;
    return 1;
}

u32 ps2_land_tested(u32 n) { return (n + n / 512u) / (n / 512u + 1u); }

u32 ps2_land_fits(const ps2_cloud_camera *cam, const ps2_sea_point *corner, u32 n) {
    u32 i, fits = 0, step = n / 512u + 1u;
    if (!cam->ok) return 0;
    for (i = 0; i < n; i += step) {
        float x = corner[i].x, y = corner[i].y;
        fits += (u32)ps2_land_settle(cam, &x, &y, corner[i].q);
    }
    return fits;
}

u32 ps2_land_lies(const u8 *ram, const ps2_cloud_camera *cam, const ps2_sea_point *corner, u32 n) {
    u32 i, lie = 0, step = n / 512u + 1u;
    if (!cam->ok) return 0;
    for (i = 0; i < n; i += step) {
        const double far = 1.0 / (corner[i].q * UNITS), a = (corner[i].x - cam->cx) / cam->fx, b = (corner[i].y - cam->cy) / cam->fy;
        ps2_land_spot s;
        double at[3];
        int k;
        for (k = 0; k < 3; k++) at[k] = cam->at[k] + (cam->right[k] * a + cam->down[k] * b + cam->ahead[k]) * far;
        lie += ps2_land_at(ram, at[0], at[1], &s) && fabs(at[2] - s.high) < 0.0005 * far;
    }
    return lie;
}
