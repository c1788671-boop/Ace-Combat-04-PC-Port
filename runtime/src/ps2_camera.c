#include "ps2_camera.h"
#include <math.h>
#include <string.h>

#define FRAME (1.0f / 59.94f)       /* the game moves everything on by this much */
#define DEG 57.29577951
#define JUMP 150.0f                 /* game units in one frame: 6600 km/h */

/* The numbers were measured in recordings of a modern game of the same series, see
   docs/technical-notes.md. */
#define HANG_PULL 0.183f            /* outside: degrees the camera stays behind for each degree of turn */
#define HANG_TIME 2.1f              /* seconds until it has caught up, mostly */
#define NOD_SIZE 0.09f              /* from the seat: degrees for each degree per second, a second */
#define NOD_MOST 2.5f
/* What the thrust lever does to the pilot's head (metres) and to the distance of the outside
   camera (a share of it): full power, the air brake, and as long as the afterburner burns. */
#define PRESSED 0.025f
#define THROWN 0.028f
#define FORWARD 0.021f
#define FURTHER 0.16f
#define CLOSER 0.18f
#define CLOSE 0.10f

float ps2_camera_ease(float now, float want, float seconds) {
    return want + (now - want) * expf(-FRAME / seconds);
}

/* v while it is small; never more than `most`. */
static float within(float v, float most) {
    float q = v / most;
    q *= q;
    return v / sqrtf(sqrtf(1.0f + q * q));
}

static float share(float v, float from, float to) {
    v = (v - from) / (to - from);
    v = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v;
    return v * v * (3.0f - 2.0f * v);
}

static float chance(ps2_camera *c) {        /* -1..1 */
    u32 v = c->seed ? c->seed : 0x2545F491u;
    v ^= v << 13; v ^= v >> 17; v ^= v << 5;
    c->seed = v;
    return (float)(v >> 8) * (2.0f / 16777216.0f) - 1.0f;
}

/* ---- turns ------------------------------------------------------------------------------- */

void ps2_camera_axes(const float turn[3], double m[3][3]) {
    double ca = cos(turn[0]), sa = sin(turn[0]), cb = cos(turn[1]), sb = sin(turn[1]),
           cc = cos(turn[2]), sc = sin(turn[2]);
    m[0][0] = cb * cc + sb * sa * sc; m[0][1] = -cb * sc + sb * sa * cc; m[0][2] = sb * ca;
    m[1][0] = ca * sc;                m[1][1] = ca * cc;                 m[1][2] = -sa;
    m[2][0] = -sb * cc + cb * sa * sc; m[2][1] = sb * sc + cb * sa * cc; m[2][2] = cb * ca;
}

void ps2_camera_turn(double m[3][3], float turn[3]) {
    double s = -m[1][2], flat = hypot(m[1][0], m[1][1]);
    turn[0] = (float)atan2(s, flat);
    if (flat > 1e-7) {
        turn[1] = (float)atan2(m[0][2], m[2][2]);
        turn[2] = (float)atan2(m[1][0], m[1][1]);
    } else {                                /* straight up or down: yaw and roll are the same thing */
        turn[1] = (float)atan2(-m[2][0], m[0][0]);
        turn[2] = 0.0f;
    }
}

static void times(double a[3][3], double b[3][3], double out[3][3]) {
    double r[3][3];
    int i, k;
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) r[i][k] = a[i][0] * b[0][k] + a[i][1] * b[1][k] + a[i][2] * b[2][k];
    memcpy(out, r, sizeof r);
}

static void back(double a[3][3], double out[3][3]) {
    double r[3][3];
    int i, k;
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) r[i][k] = a[k][i];
    memcpy(out, r, sizeof r);
}

void ps2_camera_bend(float turn[3], const float craft[3], const float by[3], const float shake[2]) {
    float t[3];
    double a[3][3], r[3][3], e[3][3];
    if (by[0] == 0.0f && by[1] == 0.0f && by[2] == 0.0f && shake[0] == 0.0f && shake[1] == 0.0f) return;
    ps2_camera_axes(turn, r);
    ps2_camera_axes(craft, a);
    t[0] = (float)(by[0] / DEG); t[1] = (float)(by[1] / DEG); t[2] = (float)(by[2] / DEG);
    ps2_camera_axes(t, e);
    times(a, e, e);
    back(a, a);
    times(e, a, e);
    times(e, r, r);
    t[0] = (float)(shake[0] / DEG); t[1] = (float)(shake[1] / DEG); t[2] = 0.0f;
    ps2_camera_axes(t, e);
    times(r, e, r);
    ps2_camera_turn(r, turn);
}

float ps2_camera_slower(float now, float want, float seconds) {
    float d = remainderf(want - now, 6.2831853f);
    return (8.0f * (1.0f - expf(-FRAME / seconds)) - 1.0f) * d;
}

void ps2_camera_engine(ps2_camera *c, float lever, int afterburner) {
    c->thrust = lever >= 0.0f && lever <= 1.0f ? 2.0f * lever - 1.0f : 0.0f;
    c->burner = afterburner != 0;
}

/* ---- what shakes it ------------------------------------------------------------------------ */

void ps2_camera_cloud(ps2_camera *c, float dense) { c->cloud = dense; }
void ps2_camera_stall(ps2_camera *c, float near) { c->stall = near; }
void ps2_camera_ground(ps2_camera *c, float speed) { c->ground = speed; }
void ps2_camera_far_blast(ps2_camera *c, float strong) { c->far_blast = strong; }

static void wave(ps2_camera *c, float wait, float size, float side) {
    int i, k = 0;
    float least = 1e9f;
    for (i = 0; i < PS2_CAMERA_WAVES; i++) {        /* a free place, or the weakest */
        float now = fabsf(c->wave[i].size) * (c->wave[i].age > 0.25f ? 0.2f : 1.0f);
        if (now < least) { least = now; k = i; }
    }
    if (least > fabsf(size)) return;
    c->wave[k].wait = wait;
    c->wave[k].age = 0.0f;
    c->wave[k].size = size;
    c->wave[k].side = side;
}

void ps2_camera_blast(ps2_camera *c, float metres, float size) {
    float a = 0.36f * size * 400.0f / fmaxf(metres, 160.0f) * (1.0f - share(metres, 1500.0f, 2500.0f));
    float wait = metres / 1700.0f;                          /* the wave outruns the sound, as in the recordings */
    int i;
    if (!(a > 0.01f)) return;
    for (i = 0; i < PS2_CAMERA_WAVES; i++) {                /* a missile and the aircraft it hits are one explosion */
        float then = c->wave[i].wait > 0.0f ? c->wave[i].wait : -c->wave[i].age;
        if (c->wave[i].size == 0.0f || c->wave[i].side != 0.0f || fabsf(then - wait) > 0.12f) continue;
        c->wave[i].size = fmaxf(c->wave[i].size, a);
        return;
    }
    wave(c, wait, a, 0.0f);
}

void ps2_camera_blow(ps2_camera *c, float size) {
    int i;
    for (i = 0; i < PS2_CAMERA_WAVES; i++)                  /* bullets that hit one after the other are one shaking */
        if (fabsf(c->wave[i].size) >= size && c->wave[i].wait <= 0.0f && c->wave[i].age < 0.1f) return;
    wave(c, 0.0f, chance(c) < 0.0f ? -size : size, chance(c));
}

/* ---- one frame ------------------------------------------------------------------------------ */

static void start(ps2_camera *c, const float at[3], const float turn[3], float speed) {
    u32 seed = c->seed;
    memset(c, 0, sizeof *c);
    c->any = 1;
    c->seed = seed;
    c->fast = -1.0f;
    c->speed = speed;
    memcpy(c->at, at, sizeof c->at);
    memcpy(c->turn, turn, sizeof c->turn);
}

/* Something that swings at `hertz` and is pushed at random: smooth, and never twice the same. */
static void swing(ps2_camera *c, float s[2], float hertz) {
    const float loss = 0.2f;
    float w = 6.2831853f * hertz * FRAME, r = expf(-loss * w), a = 2.0f * r * cosf(w * sqrtf(1.0f - loss * loss)), b = -r * r;
    float size = sqrtf((1.0f + b) * ((1.0f - b) * (1.0f - b) - a * a) / (1.0f - b));    /* so that it is 1 on average */
    float next = a * s[0] + b * s[1] + size * 1.7320508f * chance(c);
    s[1] = s[0];
    s[0] = next;
}

void ps2_camera_step(ps2_camera *c, const float at[3], const float turn[3], float speed) {
    double a[3][3], b[3][3];
    float d[3], up, side, cloud, v;
    int i, k;
    for (i = 0; i < 3; i++) if (!isfinite(at[i]) || !isfinite(turn[i])) return;
    if (!isfinite(speed)) return;
    for (i = 0; i < 3; i++) d[i] = at[i] - c->at[i];
    if (!c->any || d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > JUMP * JUMP) { start(c, at, turn, speed); return; }
    if (!memcmp(at, c->at, sizeof c->at) && !memcmp(turn, c->turn, sizeof c->turn)) return;

    ps2_camera_axes(c->turn, a);
    ps2_camera_axes(turn, b);
    back(a, a);
    times(a, b, a);
    c->rate[0] = (float)((a[2][1] - a[1][2]) * 0.5 * DEG / FRAME);
    c->rate[1] = (float)((a[0][2] - a[2][0]) * 0.5 * DEG / FRAME);
    c->rate[2] = (float)((a[1][0] - a[0][1]) * 0.5 * DEG / FRAME);
    if (c->fast >= 2.0f) { if (speed < 325.0f) c->fast = -1.0f; }       /* the same speeds as for the bang, see ps2_sfx.c */
    else if (c->fast >= 0.0f) c->fast += FRAME;
    else if (c->speed < 345.0f && speed >= 345.0f) c->fast = 0.0f;
    c->speed = speed;
    memcpy(c->at, at, sizeof c->at);
    memcpy(c->turn, turn, sizeof c->turn);

    /* While the nose turns faster and faster the head stays behind, and when it turns more
       slowly it runs ahead: out in 0.9 seconds, and back in as many. */
    v = c->nod2;
    c->nod = ps2_camera_ease(c->nod, c->rate[0], 0.05f);
    c->nod2 = ps2_camera_ease(c->nod2, c->nod, 0.05f);
    v = NOD_MOST * tanhf(NOD_SIZE / NOD_MOST * (c->nod2 - v) / FRAME);
    for (i = 0; i < 2; i++) {
        c->given[i][c->turnstile] = v;
        for (v = 0.0f, k = 0; k < PS2_CAMERA_NOD; k++) v += c->given[i][k] * (1.0f / PS2_CAMERA_NOD);
    }
    c->turnstile = (c->turnstile + 1u) % PS2_CAMERA_NOD;
    c->head = -v;
    c->lean = ps2_camera_ease(c->lean, c->rate[2], 0.64f);
    c->slide = ps2_camera_ease(c->slide, c->rate[2], 0.70f);

    /* The engine presses the pilot back, the brake throws the pilot forward.  Once the afterburner
       burns, the pilot moves forward and stays there: 4.5 seconds, and 2.2 to come back.  The outside
       camera does the same.  How fast the aircraft really gets faster does not matter. */
    c->pressed[0] = ps2_camera_ease(c->pressed[0], fmaxf(c->thrust, 0.0f), 0.34f);
    c->pressed[1] = ps2_camera_ease(c->pressed[1], c->pressed[0], 0.34f);
    c->thrown[0] = ps2_camera_ease(c->thrown[0], fminf(fmaxf(-2.0f * c->thrust, 0.0f), 1.0f), 0.5f);
    c->thrown[1] = ps2_camera_ease(c->thrown[1], c->thrown[0], 0.5f);
    c->thrown[2] = ps2_camera_ease(c->thrown[2], c->thrown[1], 0.5f);
    c->burning = c->burner == c->burned ? c->burning + FRAME : 0.0f;
    c->burned = c->burner;
    if (c->burner && c->burning > 0.3f) c->forward = fminf(c->forward + FRAME / 4.5f, 1.0f);
    if (!c->burner && c->burning > 0.2f) c->forward = fmaxf(c->forward - FRAME / 2.2f, 0.0f);

    c->high = ps2_camera_ease(c->high, HANG_PULL * HANG_TIME * c->nod, HANG_TIME);
    c->aside = ps2_camera_ease(c->aside, HANG_PULL * HANG_TIME * c->rate[1], HANG_TIME);
    c->drift = ps2_camera_ease(c->drift, -0.0072f * c->rate[2], 0.55f);

    swing(c, c->swing[0], 9.0f);
    swing(c, c->swing[1], 9.8f);
    cloud = 1.0f - expf(-4.0f * c->cloud);          /* a thin veil shakes nearly as much as a thick cloud */
    v = c->fast >= 0.0f && c->fast < 2.0f ? share(c->fast, 0.0f, 0.25f) * (1.0f - share(c->fast, 0.8f, 2.0f)) : 0.0f;
    up = 0.045f * cloud + 0.17f * c->stall * (c->ground > 0.0f ? 0.0f : 1.0f) + 0.08f * c->ground + 0.16f * c->far_blast + 0.055f * v;
    side = 0.12f * cloud + 0.06f * c->stall * (c->ground > 0.0f ? 0.0f : 1.0f) + 0.02f * c->ground + 0.12f * c->far_blast + 0.045f * v;
    c->rough[0] = ps2_camera_ease(c->rough[0], up, 0.08f);
    c->rough[1] = ps2_camera_ease(c->rough[1], side, 0.08f);
    for (i = 0; i < 2; i++) if (c->rough[i] < 1e-5f) c->rough[i] = 0.0f;

    for (i = 0; i < PS2_CAMERA_WAVES; i++) {
        if (c->wave[i].size == 0.0f) continue;
        if (c->wave[i].wait > 0.0f) { c->wave[i].wait -= FRAME; continue; }
        c->wave[i].age += FRAME;
        if (c->wave[i].age > 0.7f) memset(&c->wave[i], 0, sizeof c->wave[i]);
    }
}

void ps2_camera_look_at(const ps2_camera *c, int view, ps2_camera_pose *p) {
    float blow[2] = { 0.0f, 0.0f }, world, body, burner = share(c->forward, 0.0f, 1.0f);
    int i;
    memset(p, 0, sizeof *p);
    if (!c->any) return;
    if (view == PS2_CAMERA_BEHIND) {
        p->down = c->high > 0.0f ? within(c->high, 13.5f) : within(c->high, 9.0f);
        p->left = within(c->aside + c->drift, 9.0f);
        p->away = (FURTHER * c->pressed[1] - CLOSER * c->thrown[2]) * (1.0f - burner) - CLOSE * burner;
        p->lead[0] = 0.156f * p->down;
        p->lead[1] = 0.156f * within(c->aside, 9.0f);
        p->lead[2] = -within(0.066f * c->rate[2], 12.0f);
    } else {
        p->head = c->head;
        if (view == PS2_CAMERA_COCKPIT) {
            p->lean = 9.0f * tanhf(0.044f / 9.0f * c->lean);
            p->slide = 2.49f * tanhf(0.01306f / 2.49f * c->slide);
            p->reach = (THROWN * c->thrown[2] - PRESSED * c->pressed[1]) * (1.0f - burner) + FORWARD * burner;
        }
    }
    for (i = 0; i < PS2_CAMERA_WAVES; i++) {
        float t = c->wave[i].age, v;
        if (c->wave[i].size == 0.0f || c->wave[i].wait > 0.0f) continue;
        v = c->wave[i].size * sinf(6.2831853f * 7.5f * t) * expf(-t * t / (0.26f * 0.26f));
        blow[0] += v * (1.0f - 0.5f * fabsf(c->wave[i].side));
        blow[1] += v * c->wave[i].side;
    }
    body = view == PS2_CAMERA_BEHIND ? 0.35f : 1.0f;
    world = view == PS2_CAMERA_BEHIND ? 0.35f : 0.5f;
    for (i = 0; i < 2; i++) {
        float s = c->swing[i][0] * c->rough[i], b = within(blow[i], 1.6f);
        p->body[i] = body * s + b * (view == PS2_CAMERA_BEHIND ? 0.45f : 1.0f);
        p->world[i] = world * s + b * (view == PS2_CAMERA_BEHIND ? 0.45f : 0.75f);
    }
}

void ps2_camera_lost(float seconds, float down, ps2_camera_orbit *o) {
    const float t = fmaxf(seconds, 0.0f), away = share(t, 1.1f, 1.6f), since = fmaxf(t - 1.1f, 0.0f);
    const float near = 40.0f + 25.0f * share(down, 0.65f, 0.95f);
    const float blow = 1.1f * sinf(6.2831853f * 7.5f * t) * expf(-t * t / (0.3f * 0.3f));
    o->far = near + (115.0f - near) * away;
    o->high = 25.0f - 4.0f * away + fminf(2.7f * since, 24.0f);
    o->around = 7.5f * since;
    o->shake[0] = blow;
    o->shake[1] = -0.45f * blow;
}
