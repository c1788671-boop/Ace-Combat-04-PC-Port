#include "ps2_cloud.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define UNITS 4.92              /* game units in a metre */
#define RAM (32u << 20)
#define COLOURS 0x4104D4u       /* holds where the clouds' settings are; at 0x120 of them: middle, shadow and light, RGB and a zero */
#define HEIGHT 0xC4u            /* and there: how high they are, in game units */
#define MAP 0x29F377u           /* one byte: the number of the map with its mission */
#define COVER 0x4104ECu         /* holds where the map of the clouds is: 256 by 256 bytes, how thick they are; a field is 2048 units */
#define DRIFT 0x4104D0u         /* holds where it is kept how far they have drifted: at 0x20 to the east, at 0x28 to the north */
#define WIND 0xD0u              /* and in the settings: how far to the east and to the north it blows in a second; they drift 0.9 times that */
#define BRIEFINGS 0x3A5330u     /* where the texts beside the map of each mission's briefing are: date, place, operation, coordinates, condition */
#define RAVINES 11u             /* the map of mission 13 */
#define STORM 70.0              /* metres a second */
#define FALLS 9.0               /* metres a second at which large drops fall */
#define FLAKES 1.5              /* and snow */

static double dot3(const double *a, const double *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

int ps2_cloud_game_camera(const float *m, float fx, float fy, float w, float h,
                          ps2_cloud_camera *cam) {
    int i, k;
    cam->ok = 0;
    for (i = 0; i < 16; i++) if (!isfinite(m[i])) return 0;
    if (!(fx > 50.0f && fx < 20000.0f && fy > 50.0f && fy < 20000.0f)) return 0;
    for (i = 0; i < 3; i++)
        for (k = i; k < 3; k++) {
            const float *a = m + 4 * i, *b = m + 4 * k;
            double d = (double)a[0] * b[0] + (double)a[1] * b[1] + (double)a[2] * b[2];
            if (fabs(d - (i == k)) > 0.01) return 0;
        }
    /* the rows are the world's axes in the picture: x east, y down, z north */
    for (i = 0; i < 3; i++) {
        double *axis = i == 0 ? cam->right : i == 1 ? cam->down : cam->ahead;
        axis[0] = m[i];
        axis[1] = m[8 + i];
        axis[2] = -m[4 + i];
    }
    for (i = 0; i < 3; i++)
        cam->at[i] = -(cam->right[i] * m[12] + cam->down[i] * m[13] + cam->ahead[i] * m[14]) / UNITS;
    cam->fx = fx;
    cam->fy = fy;
    cam->cx = 0.5 * w;
    cam->cy = 0.5 * h;
    cam->ok = 1;
    return 1;
}

int ps2_cloud_game_light(const u8 *ram, float lit[3], float dark[3]) {
    u32 at = 0, k;
    if (ram) memcpy(&at, ram + COLOURS, 4);
    at &= 0x1FFFFFFFu;
    if (at < 0x100000u || at + 0x12Cu > RAM) return 0;
    for (k = 0; k < 3u; k++) {
        lit[k] = ram[at + 0x128u + k] / 255.0f;
        dark[k] = ram[at + 0x124u + k] / 255.0f;
    }
    return 1;
}

static u32 behind(const u8 *ram, u32 pointer, u32 size) {     /* where it leads, 0 if nowhere */
    u32 at;
    memcpy(&at, ram + pointer, 4);
    at &= 0x1FFFFFFFu;
    return at < 0x100000u || at + size > RAM || (at & 3u) ? 0u : at;
}

/* How far they have drifted, in metres, by the settings at `at`.  The wind blows at up to 25 m/s in most missions, but at 168 to
   305 in missions 4, 6, 12 and 15 and at 1004 in 11, so that light and shade sweep over the mountains there.  The game's own clouds
   fade out close by; clouds that are seen as far as the horizon would race.  Here no wind is stronger than a storm. */
static int drifted(const u8 *ram, u32 at, double moved[2]) {
    const u32 drift = behind(ram, DRIFT, 0x30u);
    float to[2], wind[2];
    double fast, slower;
    if (!drift) return 0;
    memcpy(&to[0], ram + drift + 0x20u, 4);
    memcpy(&to[1], ram + drift + 0x28u, 4);
    memcpy(wind, ram + at + WIND, 8);
    if (!(fabsf(to[0]) < 1e8f && fabsf(to[1]) < 1e8f)) return 0;
    fast = 0.9 * hypot(wind[0], wind[1]) / UNITS;
    slower = fast > STORM && fast < 1e6 ? STORM / fast : 1.0;
    moved[0] = slower * (to[0] / UNITS);
    moved[1] = slower * (to[1] / UNITS);
    return 1;
}

/* How high the clouds are by the settings at `at`, in game units; 0 if that cannot be.  The game has them 2 to 5 km up in most
   missions, and its aircraft fight at 1 to 2 km, so that one hardly ever met them.  In these maps, 28 and 31 are for two players,
   their undersides are so many metres up instead: where the enemies fly, or a little above where one begins, as long as that is not
   inside of a cloud.  In the others they are among them already (7, 9, 16, 17, 25; in 17 the airliners fly at 6500 m), or there are
   none.  Over the ravines (11, and 20 for two players) they stay about where they are: airships hang under them. */
static double how_high(const u8 *ram, u32 at) {
    static const struct { u8 map; u16 to; } lower[] = { { 1, 1900 }, { 2, 1750 }, { 5, 1500 }, { 8, 1300 }, { 10, 1450 }, { RAVINES, 1300 },
                                                        { 12, 1300 }, { 15, 2150 }, { 28, 2600 }, { 31, 2500 } };
    float height;
    u32 i;
    memcpy(&height, ram + at + HEIGHT, 4);
    if (!(height > 1000.0f && height < 100000.0f)) return 0.0;
    for (i = 0; i < sizeof lower / sizeof *lower; i++) if (ram[MAP] == lower[i].map) return fmin(height, lower[i].to * UNITS);
    return height;
}

/* As func_0019FFF0 of SLUS-20152 decides how many drops it draws: 280 lines over Crowne Beach (maps 8 and 28), which get
   fewer from 0.8 of the clouds' height on; up to 90 puffs in the first mission (1 and 31), as many as the cloud above is
   thick, from 0.9 on.  In all other missions it is dry, or it snows. */
double ps2_cloud_game_rain(const u8 *ram, const u8 *over, const double at[3]) {
    const u32 map = ram ? ram[MAP] : 0u;
    const int everywhere = map == 8u || map == 28u;
    u32 clouds, cover;
    double height, much = 1.0, moved[2], x, y, a, b;
    int i, k;
    if (!everywhere && map != 1u && map != 31u) return 0.0;
    clouds = behind(ram, COLOURS, 0x140u);
    if (!clouds || !((height = how_high(ram, clouds)) > 0.0)) return 0.0;
    if (!everywhere) {
        cover = behind(ram, COVER, 65536u);
        if (!cover || !drifted(ram, clouds, moved)) return 0.0;
        x = (at[0] + moved[0]) * UNITS / 2048.0 + 128.0;
        y = -(at[1] + moved[1]) * UNITS / 2048.0 + 128.0;        /* its rows run from north to south */
        if (!(fabs(x) < 1e6 && fabs(y) < 1e6)) return 0.0;
        a = x - floor(x);
        b = y - floor(y);
        i = (int)floor(x);
        k = (int)floor(y);
#define THICK(i, k) ((double)ram[cover + ((u32)(k) & 255u) * 256u + ((u32)(i) & 255u)] / 255.0)
        much = (1.0 - b) * ((1.0 - a) * THICK(i, k) + a * THICK(i + 1, k)) + b * ((1.0 - a) * THICK(i, k + 1) + a * THICK(i + 1, k + 1));
#undef THICK
        if (over) {
            const int n = PS2_CLOUD_MAP;
            i = (int)floor(x * n / 256.0) & (n - 1);
            k = (int)floor(y * n / 256.0) & (n - 1);
            much = fmin(much, over[2 * (k * n + i)] / 255.0);
        }
    }
    return much * fmin(fmax((1.0 - at[2] * UNITS / height) / (everywhere ? 0.2 : 0.1), 0.0), 1.0);
}

void ps2_cloud_camera_between(const ps2_cloud_camera *a, const ps2_cloud_camera *b, double t, ps2_cloud_camera *cam) {
    ps2_cloud_camera c = *a;
    double far, off;
    int k;
    c.ok = a->ok && b->ok;
    c.fx += t * (b->fx - a->fx);
    c.fy += t * (b->fy - a->fy);
    for (k = 0; k < 3; k++) {
        c.at[k] += t * (b->at[k] - a->at[k]);
        c.ahead[k] += t * (b->ahead[k] - a->ahead[k]);
        c.right[k] += t * (b->right[k] - a->right[k]);
    }
    far = sqrt(dot3(c.ahead, c.ahead));
    off = dot3(c.right, c.ahead) / fmax(far * far, 1e-12);
    for (k = 0; k < 3; k++) c.right[k] -= off * c.ahead[k];
    off = sqrt(dot3(c.right, c.right));
    if (!(far > 0.1) || !(off > 0.1)) c.ok = 0;         /* they look opposite ways */
    for (k = 0; k < 3 && c.ok; k++) { c.ahead[k] /= far; c.right[k] /= off; }
    for (k = 0; k < 3; k++) c.down[k] = c.ahead[(k + 1) % 3] * c.right[(k + 2) % 3] - c.ahead[(k + 2) % 3] * c.right[(k + 1) % 3];
    *cam = c;
}

void ps2_cloud_sea_camera(const ps2_sea_camera *sea, ps2_cloud_camera *cam) {
    int i;
    cam->ok = sea->ok;
    for (i = 0; i < 3; i++) {
        double *axis = i == 0 ? cam->right : i == 1 ? cam->down : cam->ahead;
        axis[0] = sea->east[i];
        axis[1] = sea->north[i];
        axis[2] = sea->up[i];
        cam->at[i] = sea->at[i];
    }
    cam->fx = sea->focal / sea->pixel_shape;
    cam->fy = sea->focal;
    cam->cx = sea->cx;
    cam->cy = sea->cy;
}

void ps2_cloud_to_sea(const ps2_cloud_camera *cam, ps2_sea_camera *sea, ps2_sea_uniform *u) {
    const double height = fmax(cam->at[2], 1.0);        /* never below the waves */
    int k;
    memset(sea, 0, sizeof *sea);
    u->eye[3] = 0.0f;
    if (!cam->ok) return;
    for (k = 0; k < 3; k++) {       /* metres east and north, times q, and q: 1 / distance in game units */
        float *row = k == 0 ? u->px : k == 1 ? u->py : u->pq;
        double by = k == 2 ? -1.0 / (UNITS * height) : 1.0 / UNITS;
        double a = by * cam->right[k] / cam->fx, b = by * cam->down[k] / cam->fy;
        row[0] = (float)a;
        row[1] = (float)b;
        row[2] = (float)(by * cam->ahead[k] - a * cam->cx - b * cam->cy);
        sea->east[k] = k == 0 ? cam->right[0] : k == 1 ? cam->down[0] : cam->ahead[0];
        sea->north[k] = k == 0 ? cam->right[1] : k == 1 ? cam->down[1] : cam->ahead[1];
        sea->up[k] = k == 0 ? cam->right[2] : k == 1 ? cam->down[2] : cam->ahead[2];
        sea->at[k] = k < 2 ? cam->at[k] : height;
        u->eye[k] = (float)sea->at[k];
        u->rise[k] = (float)sea->up[k];
    }
    u->eye[3] = 1.0f;
    u->ray[0] = (float)(1.0 / cam->fx);
    u->ray[1] = (float)(1.0 / cam->fy);
    u->ray[2] = (float)cam->cx;
    u->ray[3] = (float)cam->cy;
    sea->ok = 1;
    sea->focal = cam->fy;
    sea->pixel_shape = cam->fy / cam->fx;
    sea->units = 131072.0;
    sea->height = height;
    sea->cx = cam->cx;
    sea->cy = cam->cy;
}

double ps2_cloud_camera_gap(const ps2_cloud_camera *a, const ps2_cloud_camera *b) {
    double gap = 0.0;
    int i;
    for (i = 0; i < 3; i++) {
        gap = fmax(gap, fabs(a->right[i] - b->right[i]));
        gap = fmax(gap, fabs(a->down[i] - b->down[i]));
        gap = fmax(gap, fabs(a->ahead[i] - b->ahead[i]));
    }
    return gap;
}

/* ---- the layer ----
   func_001152D8 of SLUS-20152 scatters up to 400 cards over a square of 65536 units, which repeats, up to 2048 units
   times SPREAD above and below HEIGHT.  Each is as solid as the map of the clouds says for its place, but fades out
   nearer than 12288 units and farther than half of the 45,000 to 60,000 to which the game looks.  With 0.3 to 0.6 of
   its half width it covers its neighbours, so that they are one layer with the shape of the map: that is what is drawn
   here, near and far.  The clouds' shadows on the ground come from the same map. */
#define KINDS 0xC0u             /* bits; 2: it draws these cards, 4: their shadows on the ground */
#define CARDS 0x130u            /* how many cards: 196 to 400 in the missions, 100 in the opening */
#define SIZE 0x134u             /* a card's half width: this times 2048 to 4095 times 4.033 units */
#define SPREAD 0x138u
#define STEPS 0x4D15E0u         /* steps of the scene, 60 a second */
#define FIELD (2048.0 / UNITS)
#define SIDE (256.0 * FIELD)
#define FAR 60000.0             /* there the haze leaves 3 of 100 parts of them */
#define THICK 0.012             /* how much of the light is lost in a metre of dense cloud, as in cloud_body.glsl */
#define FLAT 1.5                /* the billows are so much wider than high; there, too */
#define TALL 3.2                /* the highest towers reach so much higher than the rest of the layer */
#define RISE 0.0015             /* so much of their width they rise in a second */
#define CLOSED 0.995            /* a cover from which on there is no hole at all */
#define CLEAR 2500.0f           /* the game's cards fade out as far as that before the camera; with few of them that leaves a clear sky */

static double tall(const ps2_cloud_layer *l) { return l->ice || l->flat ? 1.0 : TALL; }

/* In mission 13 one has to find airships that jam the radar, so no frames show where they are.  Its clouds lie over the three ravines
   and nowhere else, without any wind: a quarter of the airships hang under them or in them, and none above.  All around, the sky is
   the pale one that the game paints, which is what the briefing calls overcast.  So they stay where its artists put them, as a sheet
   that one is through within seconds. */
int ps2_cloud_layer_read(const u8 *ram, ps2_cloud_layer *layer) {
    const u32 at = ram ? behind(ram, COLOURS, 0x140u) : 0u;
    ps2_cloud_briefing says;
    u32 kinds, steps;
    float size, spread;
    double half, height;
    memset(layer, 0, sizeof *layer);
    if (!at || !(layer->map = behind(ram, COVER, 65536u)) || !drifted(ram, at, layer->moved)) return 0;
    memcpy(&kinds, ram + at + KINDS, 4);
    height = how_high(ram, at);
    memcpy(&size, ram + at + SIZE, 4);
    memcpy(&spread, ram + at + SPREAD, 4);
    memcpy(&steps, ram + STEPS, 4);
    if (!(kinds & 6u) || !(height > 0.0) || !(size > 0.1f && size < 4.0f) || !(spread >= 0.0f && spread < 8.0f)) return 0;
    half = 3072.0 * 4.033 * size / UNITS;
    layer->low = 0.12 * half;
    layer->middle = height / UNITS + layer->low;
    layer->high = 0.28 * half + 0.5 * FIELD * spread;
    layer->wide = 1.8 * half;
    layer->age = steps / 60.0;
    layer->shades = (kinds & 4u) != 0u;
    layer->few = ram[at + CARDS] + 256 * ram[at + CARDS + 1u] < 150;
    layer->any = (kinds & 2u) != 0u;
    if (layer->any && ram[MAP] == RAVINES) {
        layer->flat = layer->showers = 1;
        layer->high = 380.0;
    } else if (layer->any && ps2_cloud_briefing_read(ram, &says)) layer->cover = says.cover;
    return layer->any;
}

int ps2_cloud_briefing_read(const u8 *ram, ps2_cloud_briefing *says) {
    static const u8 maps[18] = { 1, 2, 3, 16, 4, 5, 6, 7, 8, 9, 17, 10, 11, 18, 12, 13, 14, 15 };      /* of the missions, in their order */
    char text[48], kind[3];
    unsigned cover, feet;
    u32 i, at;
    memset(says, 0, sizeof *says);
    for (i = 0; ram && i < 18u && maps[i] != ram[MAP]; i++) {}
    if (!ram || i == 18u || !(at = behind(ram, BRIEFINGS + 20u * i + 16u, sizeof text))) return 0;
    memcpy(text, ram + at, sizeof text);
    text[sizeof text - 1] = 0;
    if (sscanf(text, "CONDITION > CLOUD %3u%% %5uft (%2[^)])", &cover, &feet, kind) != 3 || cover > 100u) return 0;
    says->cover = cover / 100.0;
    says->height = 0.3048 * feet;
    says->ice = !strcmp(kind, "Ci");
    return 1;
}

/* Clouds of ice are one thin sheet, from which threads hang down. */
#define ICE_LOW 220.0
#define ICE_HIGH 130.0
#define ICE_WIDE 1300.0
#define EAST 0.866              /* the way their streaks go; in cloud_body.glsl, too */
#define SOUTH 0.5

int ps2_cloud_ice_read(const u8 *ram, ps2_cloud_layer *layer) {
    const u32 at = ram ? behind(ram, COLOURS, 0x140u) : 0u;
    ps2_cloud_briefing says;
    memset(layer, 0, sizeof *layer);
    if (!at || (ram[at + KINDS] & 2u) || !drifted(ram, at, layer->moved) || !ps2_cloud_briefing_read(ram, &says)) return 0;
    if (!says.ice || !(says.cover > 0.0) || !(says.height > 1000.0)) return 0;
    layer->cover = says.cover;
    layer->ice = 1;
    layer->low = ICE_LOW;
    layer->middle = says.height + ICE_LOW;
    layer->high = ICE_HIGH;
    layer->wide = ICE_WIDE;
    return layer->any = 1;
}

static u8 byte_of(float v) { return (u8)(v <= 0.0f ? 0.0f : v >= 1.0f ? 255.0f : v * 255.0f + 0.5f); }

static float smooth_at(int cells, u32 salt, float x, float y, float z);

/* In mission 13 the map is made of blocks with borders as straight as a ruler: a ceiling over each of the ravines one flies through,
   whose own clouds fade out before such a border is seen.  In all other missions less than half of the border goes straight
   on from one field to the next. */
static int made_of_blocks(const u8 *game) {
    int x, y, border = 0, straight = 0;
#define ON(x, y) (game[((y) & 255) * 256 + ((x) & 255)] > 127)
    for (y = 0; y < 256; y++) for (x = 0; x < 256; x++) {
        const int on = ON(x, y);
        if (on != ON(x - 1, y)) { border++; straight += ON(x, y - 1) != ON(x - 1, y - 1); }
        if (on != ON(x, y - 1)) { border++; straight += ON(x - 1, y) != ON(x - 1, y - 1); }
    }
#undef ON
    return border > 200 && 10 * straight > 7 * border;
}

/* Bends and frays those borders.  b: the map, smoothed; x, y: a place on it, 0 to 256. */
static float bent(const float (*b)[256], float x, float y) {
    const float p = x / 256.0f, q = y / 256.0f;
    float to[2], w[2][4], v = 0.0f;
    int i, k, at[2];
    to[0] = x + 5.0f * smooth_at(24, 33u, p * 24.0f, q * 24.0f, 0.5f) + 2.2f * smooth_at(64, 34u, p * 64.0f, q * 64.0f, 0.5f);
    to[1] = y + 5.0f * smooth_at(24, 35u, p * 24.0f, q * 24.0f, 0.5f) + 2.2f * smooth_at(64, 36u, p * 64.0f, q * 64.0f, 0.5f);
    for (i = 0; i < 2; i++) {
        const float whole = floorf(to[i]), t = to[i] - whole, s = 1.0f - t;
        at[i] = (int)whole;
        w[i][0] = s * s * s / 6.0f;
        w[i][1] = (4.0f - 6.0f * t * t + 3.0f * t * t * t) / 6.0f;
        w[i][2] = (4.0f - 6.0f * s * s + 3.0f * s * s * s) / 6.0f;
        w[i][3] = t * t * t / 6.0f;
    }
    for (i = 0; i < 4; i++) for (k = 0; k < 4; k++) v += w[1][i] * w[0][k] * b[(at[1] + i - 1) & 255][(at[0] + k - 1) & 255];
    return v + 1.6f * v * (0.85f - fminf(v, 0.85f)) * smooth_at(128, 37u, p * 128.0f, q * 128.0f, 0.5f);
}

/* Turns the game's map, smooth, into how thick the layer is so that it covers as much of the sky as it should.  Where there
   are too many clouds only the middle of the largest are left; where there are too few they grow, and new ones come where `more` is
   high.  What exceeds a limit is cloud.  Each place has its own, from what is within 17 km around it and to a third from all of
   the map: in some of the game's maps the sky would be empty or full for miles.  A closed sky is nowhere less than half as
   thick as it can be, and there the limit is what half of the places exceed. */
static void covered(float *v, const u8 *more, double cover) {
    enum { N = PS2_CLOUD_MAP, NODES = 16, APART = N / NODES, BINS = 1024, WIDE = 13 };
    static float wide[N * N], line[N];
    static float limit[NODES][NODES];
    static u32 many[BINS], all[BINS];
    const int reach = (int)(17000.0 / (SIDE / N));
    const int closed = cover > CLOSED;
    const double part = closed ? 0.5 : cover;
    float whole;
    int x, y, i, k, turn;
    memcpy(wide, v, sizeof wide);
    for (turn = 0; turn < 4; turn++) for (y = 0; y < N; y++) {      /* what there is within some 2 km: twice across, twice down */
        float *at = turn & 1 ? wide + y : wide + y * N, sum = 0.0f;
        const int step = turn & 1 ? N : 1;
        for (x = 0; x < N; x++) line[x] = at[x * step];
        for (x = -WIDE / 2; x <= WIDE / 2; x++) sum += line[x & (N - 1)];
        for (x = 0; x < N; x++) {
            at[x * step] = sum / WIDE;
            sum += line[(x + WIDE / 2 + 1) & (N - 1)] - line[(x - WIDE / 2) & (N - 1)];
        }
    }
    for (i = 0; i < N * N; i++) v[i] = 0.8f * v[i] + 0.4f * wide[i] + 0.6f * 2.4f * ((float)more[i] / 255.0f - 0.5f);
#define BIN(q) ((int)(((q) + 1.0f) * (BINS / 3.0f)) < 0 ? 0 : (int)(((q) + 1.0f) * (BINS / 3.0f)) >= BINS ? BINS - 1 : (int)(((q) + 1.0f) * (BINS / 3.0f)))
    memset(all, 0, sizeof all);
    for (i = 0; i < N * N; i++) all[BIN(v[i])]++;
    {   double sum = 0.0;
        for (k = BINS; k > 0 && sum < part * N * N; k--) sum += all[k - 1];
        whole = (float)k * 3.0f / BINS - 1.0f;
    }
    for (y = 0; y < NODES; y++) for (x = 0; x < NODES; x++) {
        double sum = 0.0;
        u32 there = 0;
        int dx, dy;
        memset(many, 0, sizeof many);
        for (dy = -reach; dy <= reach; dy += 3) for (dx = -reach; dx <= reach; dx += 3) if (dx * dx + dy * dy <= reach * reach) {
            many[BIN(v[((y * APART + dy) & (N - 1)) * N + ((x * APART + dx) & (N - 1))])]++;
            there++;
        }
        for (k = BINS; k > 0 && sum < part * there; k--) sum += many[k - 1];
        limit[y][x] = 0.7f * ((float)k * 3.0f / BINS - 1.0f) + 0.3f * whole;
    }
#undef BIN
    for (y = 0; y < N; y++) for (x = 0; x < N; x++) {
        const int i0 = x / APART, k0 = y / APART, i1 = (i0 + 1) % NODES, k1 = (k0 + 1) % NODES;
        float s = (float)(x % APART) / APART, t = (float)(y % APART) / APART, q;
        s *= s * (3.0f - 2.0f * s);
        t *= t * (3.0f - 2.0f * t);
        q = (1.0f - t) * ((1.0f - s) * limit[k0][i0] + s * limit[k0][i1]) + t * ((1.0f - s) * limit[k1][i0] + s * limit[k1][i1]);
        v[y * N + x] = closed ? fmaxf(0.75f + (v[y * N + x] - q) / 1.2f, 0.5f) : (v[y * N + x] - q) / 0.30f;
    }
}

/* The same map at half the size, a quarter and so on, one behind the other. */
static void smaller_maps(u8 *map) {
    int x, y, k, size;
    for (size = PS2_CLOUD_MAP / 2; size > 0; size /= 2) {
        const u8 *of = map;
        map += 8 * size * size;
        for (y = 0; y < size; y++) for (x = 0; x < size; x++) for (k = 0; k < 2; k++) {
            const u8 *p = of + 2 * (2 * y * 2 * size + 2 * x) + k, *q = p + 4 * size;
            map[2 * (y * size + x) + k] = (u8)((p[0] + p[2] + q[0] + q[2] + 2) / 4);
        }
    }
}

void ps2_cloud_map(const u8 *game, const u8 *swell, const u8 *more, double cover, int few, u8 *map) {
    static const float round[5] = { 1.0f / 16, 4.0f / 16, 6.0f / 16, 4.0f / 16, 1.0f / 16 };
    static float a[256][256], b[256][256], c[256][PS2_CLOUD_MAP], thick[PS2_CLOUD_MAP * PS2_CLOUD_MAP];
    const int n = PS2_CLOUD_MAP, fine = n / 256, blocks = made_of_blocks(game);
    float weight[PS2_CLOUD_MAP / 256][4];
    int x, y, k;
    for (y = 0; y < 256; y++) for (x = 0; x < 256; x++)         /* a card is wider than a field of the map */
        for (a[y][x] = 0.0f, k = 0; k < 5; k++) a[y][x] += round[k] * game[y * 256 + ((x + k - 2) & 255)] / 255.0f;
    for (y = 0; y < 256; y++) for (x = 0; x < 256; x++)
        for (b[y][x] = 0.0f, k = 0; k < 5; k++) b[y][x] += round[k] * a[(y + k - 2) & 255][x];
    for (k = 0; k < fine; k++) {        /* smooth between them; the game's values are those of the fields' corners */
        const float t = ((float)k + 0.5f) / (float)fine, s = 1.0f - t;
        weight[k][0] = s * s * s / 6.0f;
        weight[k][1] = (4.0f - 6.0f * t * t + 3.0f * t * t * t) / 6.0f;
        weight[k][2] = (4.0f - 6.0f * s * s + 3.0f * s * s * s) / 6.0f;
        weight[k][3] = t * t * t / 6.0f;
    }
    for (y = 0; y < 256; y++) for (x = 0; x < n; x++)
        for (c[y][x] = 0.0f, k = 0; k < 4; k++) c[y][x] += weight[x % fine][k] * b[y][(x / fine + k - 1) & 255];
    for (y = 0; y < n; y++) for (x = 0; x < n; x++) {
        float v = 0.0f;
        if (blocks) v = bent(b, ((float)x + 0.5f) / (float)fine, ((float)y + 0.5f) / (float)fine);
        else for (k = 0; k < 4; k++) v += weight[y % fine][k] * c[(y / fine + k - 1) & 255][x];
        thick[y * n + x] = v;
    }
    if (cover > 0.0) covered(thick, more, cover);
    else for (k = 0; k < n * n; k++) thick[k] = (thick[k] - (few ? 0.34f : 0.04f)) / (few ? 0.30f : 0.60f);
    for (k = 0; k < n * n; k++) {
        map[2 * k] = byte_of(thick[k]);
        map[2 * k + 1] = swell[k];
    }
    smaller_maps(map);
}

/* The airships of mission 13 hang still, wherever the game's dice have put them, and some are in the middle of that sheet: there nobody would ever find them,
   for no frame shows where they are.  In the original picture its few flat cards hide none.  So the sheet has a gap around each of these. */
#define OBJECTS 0x2A1F70u       /* points to the game's objects, which lie one after the other */
#define OBJECT 0xA0u
#define AIRSHIP 0x41u           /* at + 0x69 */
#define GAP 700.0               /* metres: no cloud up to there, */
#define GAP_ENDS 1150.0         /* and all of it from there on */
int ps2_cloud_gaps(const u8 *ram, const ps2_cloud_layer *layer, u8 *map) {
    const u32 at = ram ? behind(ram, OBJECTS, 256u * OBJECT) : 0u;
    const int side = PS2_CLOUD_MAP, reach = (int)(1.2 * GAP_ENDS / SIDE * side) + 1;
    u32 i;
    int n = 0;
    if (!at || !layer->any || ram[MAP] != RAVINES) return 0;
    for (i = 1; i < 256u; i++) {
        float p[3];
        double to[2], up;
        int x, y, k, l;
        memcpy(p, ram + at + i * OBJECT, sizeof p);
        if (ram[at + i * OBJECT + 0x69u] != AIRSHIP || !(fabsf(p[0]) < 1e6f && fabsf(p[1]) < 1e6f && fabsf(p[2]) < 1e6f)) continue;
        up = -p[1] / UNITS;
        if (up < layer->middle - layer->low - 50.0 || up > layer->middle + layer->high + 50.0) continue;
        n++;
        if (!map) continue;
        to[0] = (p[0] / UNITS / SIDE + 0.5) * side - 0.5;
        to[1] = (0.5 - p[2] / UNITS / SIDE) * side - 0.5;
        x = (int)floor(to[0]);
        y = (int)floor(to[1]);
        for (k = -reach; k <= reach; k++) for (l = -reach; l <= reach; l++) {
            const int a = (x + l) & (side - 1), b = (y + k) & (side - 1);
            const float q = (float)a / (float)side, r = (float)b / (float)side;
            const double far = hypot(x + l - to[0], y + k - to[1]) * SIDE / side * (1.0 + 0.25 * smooth_at(128, 37u, 128.0f * q, 128.0f * r, 0.5f));
            double w = (far - GAP) / (GAP_ENDS - GAP);
            u8 *is = &map[2 * (b * side + a)];
            w = w < 0.0 ? 0.0 : w > 1.0 ? 1.0 : w;
            *is = (u8)(*is * w * w * (3.0 - 2.0 * w));
        }
    }
    if (map && n) smaller_maps(map);
    return n;
}

/* ---- snow showers ----
   They fall out of the pale sky over mission 13, some 3 km wide, slant and drift: where the map of the swells is high, taken 1.3 times
   as small, with edges that billows make uneven.  In a modern flight game rain far away is like that, too: broad and even,
   with soft edges.  Mission 13 always begins with the same ones, by its own clock: the first seconds and the way to the first airships are
   clear.  cloud_body.glsl has the same. */
#define SNOW_SIZE 1.3
#define SNOW_FIRST 0.035        /* where the middle of the map is among the swells */
#define SNOW_EAST 9.0           /* metres a second that they drift */
#define SNOW_NORTH 4.0
#define SNOW_LEAN_EAST 0.45     /* so many metres for each that they fall */
#define SNOW_LEAN_SOUTH -0.22
#define SNOW_TOP 2450.0         /* metres above the sea */
#define SNOW_THICK 0.0009       /* how much of the light is lost in a metre where it snows hardest */
#define SNOW_LEVEL 3            /* in the fourth size of the map they are smooth */
#define SNOW_LEAST 0.45         /* no snow where the swells and what the billows add are lower, */
#define SNOW_MOST 0.80          /* and no more where they are higher */
#define SNOW_UNEVEN 0.35
#define SNOW_BILLOW 5200.0      /* metres; so they are drawn out from top to bottom */

/* Where a place is among the swells, from west to east and from north to south, 0..1 and on. */
static void among_showers(const ps2_cloud_layer *l, const double at[3], double to[2]) {
    to[0] = SNOW_SIZE * ((at[0] - SNOW_EAST * l->age + SNOW_LEAN_EAST * (at[2] - 2300.0)) / SIDE + 0.5) + SNOW_FIRST;
    to[1] = SNOW_SIZE * ((SNOW_NORTH * l->age - at[1] + SNOW_LEAN_SOUTH * (at[2] - 2300.0)) / SIDE + 0.5) + SNOW_FIRST;
}

double ps2_cloud_view(const ps2_cloud_layer *layer, const ps2_cloud_camera *cam,
                      float w, float h, ps2_cloud_uniform *u) {
    const double top = layer->middle + tall(layer) * layer->high,
                 over = cam->at[2] - (layer->showers ? fmax(top, SNOW_TOP) : top), under = layer->showers ? 0.0 : layer->middle - layer->low - cam->at[2];
    double at[3], steep = 0.0;
    int i;
    if (!cam->ok || !layer->any) return -1.0;
    among_showers(layer, cam->at, at);
    for (i = 0; i < 2; i++) u->snow[i] = (float)(at[i] - floor(at[i]));
    u->snow[2] = (float)cam->at[2];
    u->snow[3] = layer->showers ? (float)SNOW_THICK : 0.0f;
    u->lit[3] = (float)tall(layer);
    for (i = 0; i < 3; i++) {
        u->right[i] = (float)cam->right[i];
        u->down[i] = (float)cam->down[i];
        u->ahead[i] = (float)cam->ahead[i];
        at[i] = (i < 2 ? cam->at[i] + layer->moved[i] : FLAT * cam->at[i]) / layer->wide - (i == 2 ? RISE * layer->age : 0.0);
        u->from[i] = (float)(at[i] - 10.0 * floor(at[i] / 10.0));       /* the shaders use it 0.1 times a whole number of times */
    }
    u->right[3] = 0.0f;
    u->sun[3] = layer->cover > CLOSED ? 1.0f : 0.0f;
    u->lens[0] = (float)cam->fx;
    u->lens[1] = (float)cam->fy;
    u->lens[2] = (float)cam->cx;
    u->lens[3] = (float)cam->cy;
    u->layer[0] = (float)(layer->middle - cam->at[2]);
    u->layer[1] = (float)layer->high;
    u->layer[2] = (float)layer->low;
    u->layer[3] = (float)(1.0 / layer->wide);
    u->down[3] = layer->few ? CLEAR : 0.0f;
    at[0] = (cam->at[0] + layer->moved[0]) / SIDE;
    at[1] = -(cam->at[1] + layer->moved[1]) / SIDE;                     /* its rows run from north to south */
    if (layer->ice) {                   /* this map lies aslant: its rows go from west-north-west to east-south-east */
        const double along = EAST * at[0] + SOUTH * at[1];
        at[1] = EAST * at[1] - SOUTH * at[0];
        at[0] = along;
    }
    for (i = 0; i < 2; i++) at[i] += 0.5;
    u->map[0] = (float)(at[0] - floor(at[0]));
    u->map[1] = (float)(at[1] - floor(at[1]));
    u->map[2] = (float)(1.0 / SIDE);
    u->map[3] = (float)FAR;
    if (over <= 0.0 && under <= 0.0) return 0.0;
    for (i = 0; i < 4; i++) {           /* the steepest line of sight towards it goes through a corner */
        const double x = ((i & 1 ? w : 0.0) - cam->cx) / cam->fx, y = ((i & 2 ? h : 0.0) - cam->cy) / cam->fy,
                     up = cam->ahead[2] + x * cam->right[2] + y * cam->down[2];
        steep = fmax(steep, over > 0.0 ? -up : up);
    }
    return steep * FAR > fmax(over, under) ? fmax(over, under) / steep : -1.0;
}

/* ---- flying among the clouds ----
   The same clouds as cloud_body.glsl has. */
static void noise_at(const u8 *noise, const double p[3], double is[4]) {
    const int n = PS2_CLOUD_NOISE;
    int i, k, c[3], d[3];
    double f[3];
    for (i = 0; i < 3; i++) {
        double x = (p[i] - floor(p[i])) * n - 0.5, whole = floor(x);
        f[i] = x - whole;
        c[i] = ((int)whole + n) % n;
        d[i] = (c[i] + 1) % n;
    }
    for (i = 0; i < 4; i++) is[i] = 0.0;
    for (k = 0; k < 8; k++) {
        const int x = k & 1 ? d[0] : c[0], y = k & 2 ? d[1] : c[1], z = k & 4 ? d[2] : c[2];
        const double part = (k & 1 ? f[0] : 1.0 - f[0]) * (k & 2 ? f[1] : 1.0 - f[1]) * (k & 4 ? f[2] : 1.0 - f[2]) / 255.0;
        for (i = 0; i < 4; i++) is[i] += part * noise[4 * ((z * n + y) * n + x) + i];
    }
}

static double smooth(double from, double to, double v) {
    v = fmin(fmax((v - from) / (to - from), 0.0), 1.0);
    return v * v * (3.0 - 2.0 * v);
}

static double within(const ps2_cloud_layer *l, double z, const double much[2]) {
    const double tower = fmin(fmax(2.3 * much[1] - 1.05, 0.0), 1.0) * fmin(fmax(1.6 * much[0] - 0.4, 0.0), 1.0);
    z /= z > 0.0 ? l->high * (0.40 + 0.60 * much[1] + (tall(l) - 1.0) * tower) : l->low * (0.70 + 0.30 * much[1]);
    return much[0] - z * z;
}

static double in_tower(const ps2_cloud_layer *l, double z) { return fmin(fmax(z / l->high - 0.6, 0.0), 1.0); }
static double filled(const ps2_cloud_layer *l, double z) { return 0.12 - (l->cover > CLOSED ? 0.32 * (1.0 - smooth(0.0, 0.5, z / l->high)) : 0.0); }

/* close: right at the camera, as if looked at from there; else as on the way to the sun. */
static double density_at(const ps2_cloud_layer *l, const u8 *map, const u8 *noise, const double at[3], int close) {
    const int n = PS2_CLOUD_MAP;
    double x = ((at[0] + l->moved[0]) / SIDE + 0.5) * n - 0.5, y = (0.5 - (at[1] + l->moved[1]) / SIDE) * n - 0.5, z = at[2] - l->middle;
    double much[2], p[3], finer[3], is[4], c4[4], inside, rise, d, a = x - floor(x), b = y - floor(y);
    int i, k, c[2], e[2];
    if (z > tall(l) * l->high || z < -l->low || !(fabs(x) < 1e9 && fabs(y) < 1e9)) return 0.0;
    c[0] = (int)floor(x) & (n - 1); e[0] = (c[0] + 1) & (n - 1);
    c[1] = (int)floor(y) & (n - 1); e[1] = (c[1] + 1) & (n - 1);
    for (k = 0; k < 2; k++)
        much[k] = ((1.0 - b) * ((1.0 - a) * map[2 * (c[1] * n + c[0]) + k] + a * map[2 * (c[1] * n + e[0]) + k])
                 + b * ((1.0 - a) * map[2 * (e[1] * n + c[0]) + k] + a * map[2 * (e[1] * n + e[0]) + k])) / 255.0;
    inside = within(l, z, much);
    if (inside <= 0.0) return 0.0;
    for (i = 0; i < 3; i++) p[i] = (i < 2 ? at[i] + l->moved[i] : FLAT * at[i]) / l->wide - (i == 2 ? RISE * l->age : 0.0);
    if (close) {
        for (i = 0; i < 3; i++) finer[i] = 3.1 * p[i] + 0.31;
        noise_at(noise, finer, c4);
        for (i = 0; i < 3; i++) p[i] += 0.07 * (c4[i + 1] - 0.5);
        z += 0.035 * l->wide * (1.0 + in_tower(l, z)) * fmax(0.75 - (0.5 * c4[1] + 0.3 * c4[2] + 0.2 * c4[3]), 0.0) * smooth(0.0, 0.4, z / l->high);
        inside = within(l, z, much);
        if (inside <= 0.0) return 0.0;
    }
    noise_at(noise, p, is);
    rise = in_tower(l, z);
    d = is[0] - (0.70 - (0.70 - filled(l, z)) * sqrt(inside * (1.0 - (close ? 0.45 : 0.95) * rise))) + (close ? 0.05 : 0.10 * (1.0 - 0.5 * rise));
    if (d <= 0.0) return 0.0;
    if (close) d -= (1.0 - 0.65 * (0.5 * c4[1] + 0.3 * c4[2] + 0.2 * c4[3]) - 0.175) * 0.50 * (1.0 - smooth(0.1, 0.6, d));
    d = fmin(fmax((close ? 4.56 : 2.4) * d, 0.0), 1.0) * smooth(0.0, 0.12, inside);
    if (l->cover > CLOSED) d *= smooth(0.0, 0.3, z / l->low + (0.70 + 0.30 * much[1]) * sqrt(much[0]) + (close ? 0.2 * c4[1] + 0.3 * c4[2] + 0.5 * c4[3] - 0.5 : 0.0));
    return d;
}

/* Sums up what the clouds hold back on the way to the sun. */
static double sun_blocked(const ps2_cloud_layer *l, const u8 *map, const u8 *noise, const double at[3],
                          const float sun[3]) {
    const int steps = 24;
    double sum = 0.0, t0, t1, p[3];
    int k, s;
    if (sun[2] < 0.05f) return 0.0;
    t0 = fmax((l->middle - l->low - at[2]) / sun[2], 0.0);
    t1 = fmin((l->middle + tall(l) * l->high - at[2]) / sun[2], t0 + 6000.0);
    for (s = 0; s < steps && t1 > t0; s++) {
        const double t = t0 + (t1 - t0) * (s + 0.5) / steps;
        for (k = 0; k < 3; k++) p[k] = at[k] + sun[k] * t;
        sum += density_at(l, map, noise, p, 0) * THICK * (t1 - t0) / steps;
    }
    return sum;
}

/* How hard it snows at a place, 0 to 1. */
static double snowing(const ps2_cloud_layer *l, const u8 *map, const u8 *noise, const double at[3]) {
    const int n = PS2_CLOUD_MAP >> SNOW_LEVEL;
    const u8 *swell = map;
    double to[2], p[3], is[4], x, y, a, b, much;
    int c[2], e[2], i;
    if (!l->showers || at[2] >= SNOW_TOP) return 0.0;
    for (i = 0; i < SNOW_LEVEL; i++) swell += 2 * (PS2_CLOUD_MAP >> i) * (PS2_CLOUD_MAP >> i);
    among_showers(l, at, to);
    if (!(fabs(to[0]) < 1e6 && fabs(to[1]) < 1e6)) return 0.0;
    x = to[0] * n - 0.5;
    y = to[1] * n - 0.5;
    a = x - floor(x);
    b = y - floor(y);
    c[0] = (int)floor(x) & (n - 1); e[0] = (c[0] + 1) & (n - 1);
    c[1] = (int)floor(y) & (n - 1); e[1] = (c[1] + 1) & (n - 1);
    much = ((1.0 - b) * ((1.0 - a) * swell[2 * (c[1] * n + c[0]) + 1] + a * swell[2 * (c[1] * n + e[0]) + 1])
          + b * ((1.0 - a) * swell[2 * (e[1] * n + c[0]) + 1] + a * swell[2 * (e[1] * n + e[0]) + 1])) / 255.0;
    for (i = 0; i < 3; i++) p[i] = i < 2 ? (at[i] + l->moved[i]) / l->wide : at[2] / SNOW_BILLOW;
    noise_at(noise, p, is);
    return smooth(SNOW_LEAST, SNOW_MOST, much + SNOW_UNEVEN * (is[0] - 0.5)) * smooth(SNOW_TOP, SNOW_TOP - 250.0, at[2]);
}

void ps2_cloud_fly(ps2_cloud_flight *f, const ps2_cloud_layer *layer, const u8 *map, const u8 *noise,
                   const double at[3], const float sun[3], double seconds) {
    double dt = seconds - f->seconds, inside, water, falls, light, v[3], moved, past, snows;
    int k, cut;
    for (k = 0; k < 3; k++) v[k] = at[k] - f->at[k];
    moved = sqrt(dot3(v, v));
    cut = !f->any || dt < 0.0 || dt > 1.0 || moved > 150.0;     /* another flight */
    if (!cut && dt <= 0.0) return;                              /* the same picture again */
    inside = layer->any && !layer->few ? density_at(layer, map, noise, at, 1) : 0.0;
    light = layer->any && !layer->few ? exp(-0.5 * sun_blocked(layer, map, noise, at, sun)) : 1.0;
    snows = layer->any ? snowing(layer, map, noise, at) : 0.0;
    f->inside = (float)inside;
    water = f->snow ? 0.0 : inside;
    falls = f->snow ? 0.0 : fmin(fmax(f->falls, 0.0), 1.0);
    if (cut) {
        f->shower = (float)falls;
        if (!f->any || moved > 5000.0) {
            f->wet = f->lens = f->shower;
            f->rain = f->mist = 0.0f;
        }
        f->light = (float)light;
        f->flakes = (float)snows;
        memset(f->toward, 0, sizeof f->toward);
    } else {
        double wind, land, much;
        f->speed += (fmin(moved / dt, 800.0) - f->speed) * (1.0 - exp(-dt / 0.3));
        wind = fmin(f->speed / 250.0, 2.0);
        f->light += (float)((light - f->light) * (1.0 - exp(-dt / 0.2)));
        f->flakes += (float)((snows - f->flakes) * (1.0 - exp(-dt / 0.3)));
        /* rain wets like a cloud; in a light one the glass is half dry again before the next drops land */
        f->shower += (float)((falls - f->shower) * (1.0 - exp(-dt / 0.5)));
        land = fmax(water, f->shower);
        f->wet += (float)(dt * (1.6 * land * (1.0 - f->wet) - (water > 0.05 ? 0.0 : (0.05 + 0.22 * wind) * fmax(1.0 - 2.0 * f->shower, 0.0))));
        f->wet = f->wet < 0.0f ? 0.0f : f->wet > 1.0f ? 1.0f : f->wet;
        /* small drops are there at once in a cloud, and dry within a second or two behind it */
        f->rain += (float)((fmin(4.0 * water, 1.0) - f->rain) * (1.0 - exp(-dt / (4.0 * water > f->rain ? 0.1 : 0.8))));
        /* outside they all stay a little more than a second, and are gone within the next */
        much = fmax(water > 0.05 ? fmin(5.0 * water, 1.0) : 0.0, f->shower > 0.02f ? f->shower : 0.0);
        f->dry = much > 0.0 ? 0.0f : f->dry + (float)dt;
        f->lens += much > 0.0 ? (float)((much - f->lens) * (1.0 - exp(-dt / (water > 0.05 || much > f->lens ? 0.12 : 0.8)))) : f->dry > 1.2f ? (float)(-dt / 0.8) : 0.0f;
        f->lens = f->lens < 0.0f ? 0.0f : f->lens;
        f->mist = water > 0.05 ? f->lens : fminf(f->mist, f->lens) * (f->shower > 0.02f ? (float)exp(-dt / 0.8) : 1.0f);
        /* drops creep at one pace whatever the speed, unless there is hardly any wind */
        f->run = fmod(f->run + dt * fmin(f->speed / 120.0, 1.0), 512.0);
        /* the air is full of drops that sink slowly while the aircraft rushes through */
        if (!f->held) {
            const int fresh = dot3(f->toward, f->toward) < 0.5;
            for (k = 0; k < 3; k++) v[k] = (at[k] - f->at[k]) / dt + (k == 2 ? (f->snow ? FLAKES : FALLS) : 0.0);
            past = fmax(sqrt(dot3(v, v)), 0.1);
            f->through = fmod(f->through + past * dt, 4096.0);
            for (k = 0; k < 3; k++) f->toward[k] += (v[k] / past - f->toward[k]) * (fresh ? 1.0 : 1.0 - exp(-dt / 0.08));
            past = sqrt(dot3(f->toward, f->toward));
            for (k = 0; k < 3; k++) f->toward[k] = past > 0.1 ? f->toward[k] / past : 0.0;
        }
    }
    memcpy(f->at, at, sizeof f->at);
    f->seconds = seconds;
    f->any = 1;
}

void ps2_cloud_glass(const ps2_cloud_flight *f, const ps2_cloud_camera *cam,
                     const double craft[3][3], const float sun[3], ps2_glass_uniform *u) {
    /* the wind flows up the windscreen and back over the canopy, as if it came from below the nose */
    const double low = 0.39;            /* its cosine and sine are LOW in glass.glsl */
    const double *axis[3];
    double wind[3], over[3], toward[3], across[3], level = hypot(f->toward[0], f->toward[1]);
    int k;
    for (k = 0; k < 3; k++) {
        wind[k] = cos(low) * craft[2][k] + sin(low) * craft[1][k];
        over[k] = sin(low) * craft[2][k] - cos(low) * craft[1][k];
        toward[k] = sun[k];
    }
    axis[0] = cam->right; axis[1] = cam->down; axis[2] = cam->ahead;
    for (k = 0; k < 3; k++) {
        u->wind[k] = (float)dot3(wind, axis[k]);
        u->side[k] = (float)dot3(craft[0], axis[k]);
        u->over[k] = (float)dot3(over, axis[k]);
        u->light[k] = (float)dot3(toward, axis[k]);
    }
    for (k = 0; k < 3; k++) u->up[k] = (float)axis[k][2];
    u->up[3] = f->flakes;
    /* level, and across the way the rain comes; anything when it falls straight down */
    across[0] = level > 0.05 ? f->toward[1] / level : 1.0;
    across[1] = level > 0.05 ? -f->toward[0] / level : 0.0;
    across[2] = 0.0;
    level = dot3(across, f->toward);
    for (k = 0; k < 3; k++) across[k] -= level * f->toward[k];
    level = fmax(sqrt(dot3(across, across)), 0.1);
    for (k = 0; k < 3; k++) {
        u->rain[k] = (float)dot3(f->toward, axis[k]);
        u->fall[k] = (float)(dot3(across, axis[k]) / level);
    }
    u->rain[3] = dot3(f->toward, f->toward) > 0.5 ? f->shower : 0.0f;
    u->fall[3] = (float)f->through;
    u->air[0] = f->inside;
    u->air[1] = f->mist;
    u->wind[3] = f->wet;
    u->side[3] = (float)f->run;
    u->over[3] = f->rain;
    u->light[3] = f->light;
    u->lens[0] = (float)cam->fx;
    u->lens[1] = (float)cam->fy;
    u->lens[2] = (float)cam->cx;
    u->lens[3] = (float)cam->cy;
}

static u32 mix_bits(u32 x, u32 y, u32 z, u32 salt) {
    u32 v = x * 1597334673u ^ y * 3812015801u ^ z * 2798796415u ^ salt * 1979697957u;
    v ^= v >> 15; v *= 2246822519u;
    v ^= v >> 13; v *= 3266489917u;
    return v ^ (v >> 16);
}

/* one minus the distance to the nearest of a point in every cell; `cells` to a side, repeating */
static float cells_at(const float (*point)[3], int cells, float x, float y, float z) {
    int ix = (int)x, iy = (int)y, iz = (int)z, a, b, c;
    float best = 9.0f;
    for (a = -1; a <= 1; a++) for (b = -1; b <= 1; b++) for (c = -1; c <= 1; c++) {
        int gx = ix + a, gy = iy + b, gz = iz + c;
        const float *p = point[((gz + cells) % cells * cells + (gy + cells) % cells) * cells + (gx + cells) % cells];
        float dx = (float)gx + p[0] - x, dy = (float)gy + p[1] - y, dz = (float)gz + p[2] - z;
        float d = dx * dx + dy * dy + dz * dz;
        if (d < best) best = d;
    }
    best = 1.0f - sqrtf(best);
    return best > 0.0f ? best : 0.0f;
}

static float slope_at(int cells, u32 salt, int x, int y, int z, float dx, float dy, float dz) {
    u32 h = mix_bits((u32)((x + cells) % cells), (u32)((y + cells) % cells), (u32)((z + cells) % cells), salt);
    float a = (h & 1u) ? dx : -dx, b = (h & 2u) ? dy : -dy, c = (h & 4u) ? dz : -dz;
    switch ((h >> 3) % 3u) { case 0: return a + b; case 1: return b + c; default: return a + c; }
}

static float smooth_at(int cells, u32 salt, float x, float y, float z) {     /* gradient noise, -1..1 */
    int ix = (int)x, iy = (int)y, iz = (int)z, i;
    float fx = x - (float)ix, fy = y - (float)iy, fz = z - (float)iz, v[8];
    float ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy), uz = fz * fz * (3.0f - 2.0f * fz);
    for (i = 0; i < 8; i++) {
        int a = i & 1, b = i >> 1 & 1, c = i >> 2;
        v[i] = slope_at(cells, salt, ix + a, iy + b, iz + c, fx - (float)a, fy - (float)b, fz - (float)c);
    }
    for (i = 0; i < 4; i++) v[i] = v[2 * i] + (v[2 * i + 1] - v[2 * i]) * ux;
    v[0] += (v[1] - v[0]) * uy;
    v[2] += (v[3] - v[2]) * uy;
    return v[0] + (v[2] - v[0]) * uz;
}

void ps2_cloud_swell(u8 *swell) {
    const int n = PS2_CLOUD_MAP;
    int x, y;
    for (y = 0; y < n; y++) for (x = 0; x < n; x++) {       /* swells some 1700 m wide, others of half that on them, and groups of them */
        const float a = ((float)x + 0.5f) / (float)n, b = ((float)y + 0.5f) / (float)n;
        *swell++ = byte_of(0.45f + 0.55f * smooth_at(20, 30u, a * 20.0f, b * 20.0f, 0.5f) + 0.65f * smooth_at(64, 31u, a * 64.0f, b * 64.0f, 0.5f)
                           + 0.35f * smooth_at(128, 32u, a * 128.0f, b * 128.0f, 0.5f));
    }
}

/* The same in two dimensions, with fewer cells from one side to the other than from top to bottom: so they are long. */
static float long_at(int along, int across, u32 salt, float x, float y) {
    static const float way[8][2] = { { 1.4f, 0.0f }, { -1.4f, 0.0f }, { 0.0f, 1.4f }, { 0.0f, -1.4f }, { 1.0f, 1.0f }, { -1.0f, 1.0f }, { 1.0f, -1.0f }, { -1.0f, -1.0f } };
    const float wx = floorf(x), wy = floorf(y), fx = x - wx, fy = y - wy, ux = fx * fx * (3.0f - 2.0f * fx), uy = fy * fy * (3.0f - 2.0f * fy);
    float v[4];
    int i;
    for (i = 0; i < 4; i++) {
        const int a = (((int)wx + (i & 1)) % along + along) % along, b = (((int)wy + (i >> 1)) % across + across) % across;
        const float *w = way[mix_bits((u32)a, (u32)b, 0u, salt) & 7u];
        v[i] = w[0] * (fx - (float)(i & 1)) + w[1] * (fy - (float)(i >> 1));
    }
    return (v[0] + (v[1] - v[0]) * ux) * (1.0f - uy) + (v[2] + (v[3] - v[2]) * ux) * uy;
}

void ps2_cloud_ice(u8 *ice) {
    const int n = PS2_CLOUD_MAP;
    int x, y;
    for (y = 0; y < n; y++) for (x = 0; x < n; x++) {       /* groups of 8 by 5 km, in them streaks of 7 and 4 km, which bend a little */
        const float a = ((float)x + 0.5f) / (float)n, b = ((float)y + 0.5f) / (float)n;
        const float c = b + 0.020f * long_at(6, 8, 40u, a * 6.0f, b * 8.0f) + 0.006f * long_at(17, 23, 41u, a * 17.0f, b * 23.0f);
        *ice++ = byte_of(0.5f + (long_at(13, 21, 42u, a * 13.0f, c * 21.0f) + 0.6f * long_at(16, 60, 43u, a * 16.0f, c * 60.0f)
                                 + 0.4f * long_at(30, 150, 44u, a * 30.0f, c * 150.0f)) / 3.0f);
    }
}

float ps2_cloud_ice_limit(const u8 *ice, double cover) {
    const int n = PS2_CLOUD_MAP;
    u32 many[1024] = { 0 }, sum = 0;
    int x, y, k;
    for (y = 0; y < n; y++) for (x = 0; x < n; x++) {
#define THERE(size, shift) ((float)ice[(int)((float)y * size + shift * (float)n) % n * n + (int)((float)x * size + shift * (float)n) % n] / 255.0f)
        k = (int)(1024.0f * (THERE(1.0f, 0.0f) + 0.5f * (THERE(5.0f, 0.37f) - 0.5f) + 0.3f * (THERE(17.0f, 0.71f) - 0.5f)));
#undef THERE
        many[k < 0 ? 0 : k > 1023 ? 1023 : k]++;
    }
    for (k = 1024; k > 0 && sum < cover * n * n; k--) sum += many[k - 1];
    return (float)k / 1024.0f;
}

void ps2_cloud_more(u8 *more) {
    const int n = PS2_CLOUD_MAP;
    int x, y;
    for (y = 0; y < n; y++) for (x = 0; x < n; x++) {       /* clouds of 4 km in groups of twice that, with bays of 2 km */
        const float a = ((float)x + 0.5f) / (float)n, b = ((float)y + 0.5f) / (float)n;
        *more++ = byte_of(0.5f + (0.8f * smooth_at(12, 51u, a * 12.0f, b * 12.0f, 0.5f) + 0.8f * smooth_at(26, 52u, a * 26.0f, b * 26.0f, 0.5f)
                                  + 0.35f * smooth_at(60, 53u, a * 60.0f, b * 60.0f, 0.5f)) / 2.4f);
    }
}

void ps2_cloud_noise(u8 *rgba) {
    static float point[4][16 * 16 * 16][3];
    static const int cells[4] = {4, 6, 11, 16};
    const int n = PS2_CLOUD_NOISE;
    int x, y, z, k;
    for (k = 0; k < 4; k++)
        for (x = 0; x < cells[k] * cells[k] * cells[k]; x++)
            for (y = 0; y < 3; y++)
                point[k][x][y] = (float)(mix_bits((u32)x, (u32)y, 7u, (u32)k + 1u) >> 8) / 16777216.0f;
    for (z = 0; z < n; z++) for (y = 0; y < n; y++) for (x = 0; x < n; x++) {
        float px = (float)x / (float)n, py = (float)y / (float)n, pz = (float)z / (float)n;
        float c[4], soft = 0.0f, size = 1.0f;
        for (k = 0; k < 4; k++)
            c[k] = cells_at((const float (*)[3])point[k], cells[k], px * (float)cells[k], py * (float)cells[k], pz * (float)cells[k]);
        for (k = 0; k < 3; k++, size *= 0.5f)
            soft += size * smooth_at(4 << k, 20u + (u32)k, px * (float)(4 << k), py * (float)(4 << k), pz * (float)(4 << k));
        soft = 0.5f + 0.45f * soft;
        *rgba++ = byte_of(0.45f * soft + 0.40f * c[0] + 0.25f * c[1]);
        *rgba++ = byte_of(c[1]);
        *rgba++ = byte_of(c[2]);
        *rgba++ = byte_of(c[3]);
    }
}
