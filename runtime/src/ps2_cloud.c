#include "ps2_cloud.h"

#include <math.h>
#include <string.h>

#define UNITS 4.92              /* game units in a metre */
#define RAM (32u << 20)
#define COLOURS 0x4104D4u       /* holds where the clouds' settings are; at 0x120 of them: middle, shadow and light, RGB and a zero */
#define HEIGHT 0xC4u            /* and there: how high they are, in game units */
#define MAP 0x29F377u           /* one byte: the number of the map with its mission */
#define COVER 0x4104ECu         /* holds where the map of the clouds is: 256 by 256 bytes, how thick they are; a field is 2048 units */
#define DRIFT 0x4104D0u         /* holds where it is kept how far they have drifted: at 0x20 to the east, at 0x28 to the north */
#define FALLS 9.0               /* metres a second at which large drops fall */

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

/* As func_0019FFF0 of SLUS-20152 decides how many drops it draws: 280 lines over Crowne Beach (maps 8 and 28), which get
   fewer from 0.8 of the clouds' height on; up to 90 puffs in the first mission (1 and 31), as many as the cloud above is
   thick, from 0.9 on.  In all other missions it is dry, or it snows. */
double ps2_cloud_game_rain(const u8 *ram, const double at[3]) {
    const u32 map = ram ? ram[MAP] : 0u;
    const int everywhere = map == 8u || map == 28u;
    u32 clouds, cover, drift;
    float height, moved[2];
    double much = 1.0, x, y, a, b;
    int i, k;
    if (!everywhere && map != 1u && map != 31u) return 0.0;
    clouds = behind(ram, COLOURS, 0x130u);
    if (!clouds) return 0.0;
    memcpy(&height, ram + clouds + HEIGHT, 4);
    if (!(height > 1000.0f && height < 100000.0f)) return 0.0;
    if (!everywhere) {
        cover = behind(ram, COVER, 65536u);
        drift = behind(ram, DRIFT, 0x30u);
        if (!cover || !drift) return 0.0;
        memcpy(&moved[0], ram + drift + 0x20u, 4);
        memcpy(&moved[1], ram + drift + 0x28u, 4);
        x = (at[0] * UNITS + moved[0]) / 2048.0 + 128.0;
        y = -(at[1] * UNITS + moved[1]) / 2048.0 + 128.0;        /* its rows run from north to south */
        if (!(fabs(x) < 1e6 && fabs(y) < 1e6)) return 0.0;
        a = x - floor(x);
        b = y - floor(y);
        i = (int)floor(x);
        k = (int)floor(y);
#define THICK(i, k) ((double)ram[cover + ((u32)(k) & 255u) * 256u + ((u32)(i) & 255u)] / 255.0)
        much = (1.0 - b) * ((1.0 - a) * THICK(i, k) + a * THICK(i + 1, k)) + b * ((1.0 - a) * THICK(i, k + 1) + a * THICK(i + 1, k + 1));
#undef THICK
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

/* The game draws a cloud at twice the stored depth of its distance, so that it is never
   cut by hills behind it. */
static double card_distance(const ps2_cloud_camera *cam, float z) {
    return cam->depth[0] / (0.5 * (double)z + cam->depth[1]) / UNITS;
}

static float seed_of(const ps2_cloud *c) {      /* keeps its look when met again */
    double r = floor(c->radius[0] / 40.0) * 0.6180339887 + floor(c->radius[1] / 40.0) * 0.7548776662;
    return (float)(r - floor(r));
}

/* Where the cloud's card is on the screen.  Returns its distance. */
static double card_of(const ps2_cloud *c, const ps2_cloud_camera *cam, double *x, double *y) {
    double v[3], d;
    int i;
    for (i = 0; i < 3; i++) v[i] = c->at[i] - cam->at[i];
    d = dot3(v, cam->ahead);
    if (d > 1.0) {
        *x = cam->cx + cam->fx * dot3(v, cam->right) / d;
        *y = cam->cy + cam->fy * dot3(v, cam->down) / d;
    }
    return d;
}

void ps2_cloud_follow(ps2_cloud_sky *sky, const ps2_cloud_camera *cam,
                      const ps2_cloud_card *cards, u32 n, float w, float h) {
    double step[3];
    int seen[PS2_CLOUD_KNOWN] = {0};
    int i, cut;
    u32 k;
    if (!cam->ok) return;
    for (i = 0; i < 3; i++) step[i] = cam->at[i] - sky->at[i];
    cut = !sky->any || dot3(step, step) > 1500.0 * 1500.0;     /* another scene, or moved by a script */
    memcpy(sky->at, cam->at, sizeof sky->at);
    sky->any = 1;
    for (k = 0; k < n; k++) {
        const ps2_cloud_card *c = &cards[k];
        double d = card_distance(cam, c->z), at[3], radius[2], best = 1e30;
        float solid = c->alpha / 128.0f;
        int found = -1, spare = -1;
        if (d < 50.0 || !(c->rx > 0.5f) || !(c->ry > 0.5f)) continue;
        for (i = 0; i < 3; i++)
            at[i] = cam->at[i] + d * (cam->ahead[i] + cam->right[i] * (c->x - cam->cx) / cam->fx
                                      + cam->down[i] * (c->y - cam->cy) / cam->fy);
        radius[0] = d * c->rx / cam->fx;
        radius[1] = d * c->ry / cam->fy;
        for (i = 0; i < PS2_CLOUD_KNOWN; i++) {
            ps2_cloud *o = &sky->cloud[i];
            double v[3], gap;
            if (!o->used) { if (spare < 0) spare = i; continue; }
            if (seen[i] || fabs(o->radius[0] / radius[0] - 1.0) > 0.03) continue;
            v[0] = o->at[0] - at[0]; v[1] = o->at[1] - at[1]; v[2] = o->at[2] - at[2];
            gap = dot3(v, v);
            if (gap < best && gap < (150.0 + 0.04 * d) * (150.0 + 0.04 * d)) { best = gap; found = i; }
        }
        if (found >= 0) {
            ps2_cloud *o = &sky->cloud[found];
            double d1 = d / radius[0];
            for (i = 0; i < 3; i++) o->at[i] += 0.1 * (at[i] - o->at[i]);
            o->radius[0] += 0.1 * (radius[0] - o->radius[0]);
            o->radius[1] += 0.1 * (radius[1] - o->radius[1]);
            /* the game fades a card out before the player reaches it: this one stays */
            if (d1 > 2.5 || solid > o->solid) o->solid = solid;
            o->missed = 0;
            seen[found] = 1;
            continue;
        }
        if (spare < 0) {        /* forget the one not seen for longest */
            u32 longest = 0;
            for (i = 0; i < PS2_CLOUD_KNOWN; i++)
                if (!seen[i] && sky->cloud[i].missed > longest) { longest = sky->cloud[i].missed; spare = i; }
            if (spare < 0) continue;
        }
        {   ps2_cloud *o = &sky->cloud[spare];
            memset(o, 0, sizeof *o);
            memcpy(o->at, at, sizeof at);
            memcpy(o->radius, radius, sizeof radius);
            o->solid = o->shown = solid;
            o->seed = seed_of(o);
            o->used = 1;
            seen[spare] = 1;
        }
    }
    for (i = 0; i < PS2_CLOUD_KNOWN; i++) {
        ps2_cloud *o = &sky->cloud[i];
        double x = 0.0, y = 0.0, d;
        if (!o->used) continue;
        if (!seen[i]) {
            o->missed++;
            if (cut) { o->used = 0; continue; }
            d = card_of(o, cam, &x, &y);
            /* well inside the picture and not near, yet not drawn: the game dropped it */
            if (d > 2.5 * o->radius[0] && x > 0.1 * w && x < 0.9 * w && y > 0.1 * h && y < 0.9 * h) {
                o->solid = 0.0f;
                if (o->shown < 0.01f) { o->used = 0; continue; }
            }
        }
        o->shown += fminf(fmaxf(o->solid - o->shown, -0.02f), 0.02f);
    }
}

u32 ps2_cloud_view(const ps2_cloud_sky *sky, const ps2_cloud_camera *cam,
                   float w, float h, ps2_cloud_uniform *u) {
    struct { double d; int i; } list[PS2_CLOUD_KNOWN];
    u32 n = 0, k;
    int i;
    double side = hypot(0.5 * w / cam->fx, 1.0), high = hypot(0.5 * h / cam->fy, 1.0);
    if (!cam->ok) return 0;
    for (i = 0; i < PS2_CLOUD_KNOWN; i++) {
        const ps2_cloud *c = &sky->cloud[i];
        double v[3], r, z, d;
        u32 at;
        if (!c->used || c->shown <= 0.004f) continue;
        for (k = 0; k < 3; k++) v[k] = c->at[k] - cam->at[k];
        r = fmax(c->radius[0], c->radius[1]);
        z = dot3(v, cam->ahead);
        if (z < -r || fabs(dot3(v, cam->right)) > 0.5 * w / cam->fx * z + r * side
            || fabs(dot3(v, cam->down)) > 0.5 * h / cam->fy * z + r * high) continue;
        d = sqrt(dot3(v, v));
        for (at = n++; at > 0 && list[at - 1].d > d; at--) list[at] = list[at - 1];
        list[at].d = d;
        list[at].i = i;
    }
    if (n > PS2_CLOUD_MOST) n = PS2_CLOUD_MOST;
    for (k = 0; k < n; k++) {
        const ps2_cloud *c = &sky->cloud[list[k].i];
        for (i = 0; i < 3; i++) u->place[k][i] = (float)(c->at[i] - cam->at[i]);
        u->place[k][3] = c->seed;
        u->size[k][0] = (float)c->radius[0];
        u->size[k][1] = (float)c->radius[1];
        u->size[k][2] = c->shown;
        u->size[k][3] = 0.0f;
    }
    for (i = 0; i < 3; i++) {
        u->right[i] = (float)cam->right[i];
        u->down[i] = (float)cam->down[i];
        u->ahead[i] = (float)cam->ahead[i];
    }
    u->right[3] = (float)n;
    u->lens[0] = (float)cam->fx;
    u->lens[1] = (float)cam->fy;
    u->lens[2] = (float)cam->cx;
    u->lens[3] = (float)cam->cy;
    return n;
}

/* ---- flying among the clouds ----
   The same clouds as cloud.frag draws, without their finest billows. */
static double noise_at(const u8 *noise, const double p[3]) {
    const int n = PS2_CLOUD_NOISE;
    int i, k, c[3], d[3];
    double f[3], sum = 0.0;
    for (i = 0; i < 3; i++) {
        double x = (p[i] - floor(p[i])) * n - 0.5, whole = floor(x);
        f[i] = x - whole;
        c[i] = ((int)whole + n) % n;
        d[i] = (c[i] + 1) % n;
    }
    for (k = 0; k < 8; k++) {
        int x = k & 1 ? d[0] : c[0], y = k & 2 ? d[1] : c[1], z = k & 4 ? d[2] : c[2];
        sum += (k & 1 ? f[0] : 1.0 - f[0]) * (k & 2 ? f[1] : 1.0 - f[1]) * (k & 4 ? f[2] : 1.0 - f[2])
             * noise[4 * ((z * n + y) * n + x)];
    }
    return sum / 255.0;
}

static double full_wide(const ps2_cloud *c) { return 0.66 * c->radius[0]; }
static double full_high(const ps2_cloud *c) { return 0.56 * c->radius[1]; }

/* p: from the middle of the cloud */
static double density_at(const ps2_cloud *c, const u8 *noise, const double p[3], double seconds) {
    double r = full_wide(c), x = p[0] / r, y = p[1] / r, z = p[2] / full_high(c), inside, at[3], d;
    if (z < 0.0) z *= 1.5;
    inside = 1.0 - x * x - y * y - z * z;
    if (inside <= 0.0) return 0.0;
    at[0] = p[0] / (1.9 * r) + c->seed;
    at[1] = p[1] / (1.9 * r) + c->seed * 7.13;
    at[2] = p[2] / (1.9 * r) + c->seed * 3.71 - 0.0015 * seconds;
    d = noise_at(noise, at) - (0.70 - 0.58 * sqrt(inside)) + 0.10;
    d = fmin(fmax(2.4 * d, 0.0), 1.0);
    return inside < 0.12 ? d * inside / 0.12 : d;
}

/* Sums up what the clouds hold back on the way to the sun. */
static double sun_blocked(const ps2_cloud_sky *sky, const u8 *noise, const double at[3],
                          const float sun[3], double seconds) {
    double sum = 0.0;
    int i, k, s;
    for (i = 0; i < PS2_CLOUD_KNOWN; i++) {
        const ps2_cloud *c = &sky->cloud[i];
        double v[3], a = 0.0, b = 0.0, e = -1.0, t0, t1, r[3], root;
        if (!c->used || c->shown <= 0.02f) continue;
        r[0] = r[1] = full_wide(c);
        r[2] = full_high(c);
        for (k = 0; k < 3; k++) {
            v[k] = at[k] - c->at[k];
            a += sun[k] * sun[k] / (r[k] * r[k]);
            b += sun[k] * v[k] / (r[k] * r[k]);
            e += v[k] * v[k] / (r[k] * r[k]);
        }
        root = b * b - a * e;
        if (root <= 0.0) continue;
        root = sqrt(root);
        t0 = fmax((-b - root) / a, 0.0);
        t1 = (-b + root) / a;
        if (t1 <= t0) continue;
        for (s = 0; s < 12; s++) {
            double t = t0 + (t1 - t0) * (s + 0.5) / 12.0, p[3];
            for (k = 0; k < 3; k++) p[k] = v[k] + sun[k] * t;
            sum += density_at(c, noise, p, seconds) * (t1 - t0) / 12.0 * (3.0 + 22.0 * c->shown) / (2.0 * r[0]);
        }
    }
    return sum;
}

void ps2_cloud_fly(ps2_cloud_flight *f, const ps2_cloud_sky *sky, const u8 *noise,
                   const double at[3], const float sun[3], double seconds) {
    double dt = seconds - f->seconds, inside = 0.0, water, falls, light, v[3], moved, past;
    int i, k, cut;
    for (k = 0; k < 3; k++) v[k] = at[k] - f->at[k];
    moved = sqrt(dot3(v, v));
    cut = !f->any || dt < 0.0 || dt > 1.0 || moved > 150.0;     /* another flight */
    if (!cut && dt <= 0.0) return;                              /* the same picture again */
    for (i = 0; i < PS2_CLOUD_KNOWN; i++) {
        const ps2_cloud *c = &sky->cloud[i];
        if (!c->used) continue;
        for (k = 0; k < 3; k++) v[k] = at[k] - c->at[k];
        inside = fmax(inside, density_at(c, noise, v, seconds) * fmin(4.0 * c->shown, 1.0));
    }
    light = exp(-0.5 * sun_blocked(sky, noise, at, sun, seconds));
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
        memset(f->toward, 0, sizeof f->toward);
    } else {
        double wind, land, much;
        for (k = 0; k < 3; k++) f->way[k] = moved > 0.2 ? (at[k] - f->at[k]) / moved : 0.0;
        f->speed += (fmin(moved / dt, 800.0) - f->speed) * (1.0 - exp(-dt / 0.3));
        wind = fmin(f->speed / 250.0, 2.0);
        f->light += (float)((light - f->light) * (1.0 - exp(-dt / 0.2)));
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
            for (k = 0; k < 3; k++) v[k] = (at[k] - f->at[k]) / dt + (k == 2 ? FALLS : 0.0);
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

static u8 byte_of(float v) { return (u8)(v <= 0.0f ? 0.0f : v >= 1.0f ? 255.0f : v * 255.0f + 0.5f); }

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
