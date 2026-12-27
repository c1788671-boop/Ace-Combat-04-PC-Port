/* AC4's cameras (SLUS-20152), changed as ps2_camera.c says.

   Once a frame func_0010CB80 fills one view of 0x440 bytes for each player: where the aircraft
   is and how it is turned, what the view adds to that, and the lens.  func_0010D760 works out two
   cameras from it: one for the world and the HUD, one, at +0x270, for the cockpit or the own aircraft.
   func_001029E0 then makes their matrices.  Everything is written anew in every frame, so
   what is changed here never adds up.  Take-off, landing and the end of a mission have views
   of their own, which stay as they are.  The one of an aircraft that is lost begins 590 m away and
   leaves at 230 m/s, and that of the replay looks down from 640 m: where ps2_wreck.c shows how it
   breaks apart and comes down, both stay near that. */
#include "ps2_runtime.h"
#include "ps2_hook.h"
#include "ps2_camera.h"
#include "ps2_land.h"
#include "ps2_settings.h"
#include <math.h>
#include <string.h>

#define GAME_POINTERS 0x4159F0u                 /* the game's gp */
#define GAME_VIEWS (GAME_POINTERS - 0x552Cu)    /* all of these are pointers */
#define GAME_PHASE (GAME_POINTERS - 0x5548u)
#define GAME_MODELS (GAME_POINTERS - 0x53A0u)   /* one for each player: how this type of aircraft flies */
#define GAME_CRAFT 0x2A1F70u                    /* pointers to every aircraft, the players' first */
#define GAME_CLOCK 0x4D15E0u                    /* steps of the scene */
#define FLIES 0x1000000u                        /* in an aircraft's +0x4C */
#define VIEW_BYTES 0x440u
#define PLAYERS 2u
#define METRE 4.92f
#define COCKPIT_METRE 49.2f                     /* cockpits are drawn ten times as large as they are */
#define DEG 57.29577951f

static struct {
    ps2_camera cam;
    ps2_camera_pose pose;
    int posed;                      /* the pose belongs to the view that is being worked out */
    float zoom, lens;               /* how far it is zoomed, 0..1, and what the lens is at 1 */
    float size;                     /* how much smaller movements must be in this lens to look the same */
    float falls;                    /* 0..1: while an own aircraft falls the camera is nearer, and aside, out of its smoke */
    float stall, ground, far_blast;
    int stall_age, ground_age, blast_age, burner_age;
} players[PLAYERS];
static volatile float cloud_dense;
static volatile int cloud_age = 1000;

static float rf(u32 a) { ps2_fpr v; v.u = ps2_r32(a); return v.f; }
static void wf(u32 a, float f) { ps2_fpr v; v.f = f; ps2_w32(a, v.u); }
static void rv(u32 a, float *v) { v[0] = rf(a); v[1] = rf(a + 4u); v[2] = rf(a + 8u); }
static void wv(u32 a, const float *v) { wf(a, v[0]); wf(a + 4u, v[1]); wf(a + 8u, v[2]); }
static int there(u32 a) { return a >= 0x100000u && a < 0x1FFF000u && !(a & 3u); }

void ps2_hle_camera_cloud(float inside) { cloud_dense = inside; cloud_age = 0; }

/* Where to look: the stick, and in target view the target, seen from the middle of the view. */
static void look(u32 view) {
    u32 bits = ps2_r8(view + 8u), all = ps2_r32(GAME_VIEWS) + 0x1668u;
    float to[3], now[3], add[3];
    int i;
    if (!(ps2_r32(view) & 0x100u) || (ps2_r32(all) & 0x100u)) return;   /* it begins anew: at once */
    rv(view + 0x40u, add);
    rv(view + 0x80u, now);
    memcpy(to, add, sizeof to);
    if (bits & 8u) {
        double a[3][3], d[3], p[3] = { 0.0, 0.0, 0.0 }, len = 0.0;
        float turn[3], at[3], off[3], far[3];
        rv(view + 0x10u, at);
        rv(view + 0x20u, turn);
        rv(view + 0x30u, off);
        rv(view + 0x70u, far);
        ps2_camera_axes(turn, a);
        for (i = 0; i < 3; i++) d[i] = far[i] - at[i] - (bits & 4u ? a[i][0] * off[0] + a[i][1] * off[1] + a[i][2] * off[2] : 0.0);
        for (i = 0; i < 3; i++) { p[i] = a[0][i] * d[0] + a[1][i] * d[1] + a[2][i] * d[2]; len += p[i] * p[i]; }
        if (!(len > 1e-6)) return;
        to[0] += (float)asin(-p[1] / sqrt(len));
        to[1] += (float)atan2(p[0], p[2]);
        to[2] += rf(view + 0xCu);
    }
    for (i = 0; i < 3; i++) add[i] += ps2_camera_slower(now[i], to[i], 0.245f);
    wv(view + 0x40u, add);
    ps2_w8(view + 8u, bits | 2u);
}

/* The view without cockpit magnifies the target as long as the button is held. */
static void zoom(u32 n, u32 view, u32 pilot) {
    float usual = rf(GAME_POINTERS - 0x7F3Cu), lens = rf(view + 0xB0u + 0x168u), in = rf(pilot + 0x18Cu);
    if (in > 0.001f) players[n].lens = usual + (lens - usual) / in;
    players[n].zoom = ps2_camera_ease(players[n].zoom, in, 0.18f);
    if (players[n].zoom < 0.002f || !(players[n].lens > usual)) return;
    lens = usual + (players[n].lens - usual) * players[n].zoom;
    wf(view + 0xB0u + 0x168u, lens);
    wf(view + 0x270u + 0x168u, lens);
    players[n].size = usual / lens;
}

/* The own aircraft is shot down or has flown into something.  The game has found a direction from which the land does not hide it. */
static void lost(u32 n, u32 view, float seconds, const float *craft, float pitch, float metres_per_second) {
    ps2_camera_orbit o;
    float way, up, back, at[3], to[3];
    int i;
    ps2_camera_lost(seconds, -sinf(pitch), &o);
    players[n].falls = seconds < 0.9f ? 0.0f : ps2_camera_ease(players[n].falls, metres_per_second > 50.0f ? 1.0f : 0.0f, 0.8f);
    o.far = fminf(o.far, 115.0f - 40.0f * players[n].falls);
    way = rf(view + 0x434u) + (o.around + 50.0f * players[n].falls) / DEG;
    up = tanf(o.high / DEG);
    back = o.far * cosf(o.high / DEG);
    for (i = 1; i <= 6; i++) {                      /* over what the land has in between */
        const float far = back * (float)i / 6.0f;
        ps2_land_spot on;
        if (ps2_land_at(ps2_ram, (craft[0] / METRE - sinf(way) * far), (craft[2] / METRE - cosf(way) * far), &on))
            up = fmaxf(up, (on.high + 5.0f + craft[1] / METRE) / far);
    }
    at[0] = craft[0] - sinf(way) * back * METRE;
    at[1] = craft[1] - up * back * METRE;
    at[2] = craft[2] - cosf(way) * back * METRE;
    to[0] = craft[0];
    to[1] = craft[1] - 0.11f * o.far * METRE;
    to[2] = craft[2];
    wv(view + 0x10u, at);
    wv(view + 0x70u, to);
    memset(&players[n].pose, 0, sizeof players[n].pose);
    memcpy(players[n].pose.world, o.shake, sizeof o.shake);
    players[n].size = 1.0f;
    players[n].posed = 1;
}

static float speed_of(u32 own) {
    float v[3];
    rv(own + 0x20u, v);
    return sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]) * 59.94f / METRE;
}

/* The replay works its views out elsewhere; 0x1A is the one for this, with 0x80 in its first step.  The direction is still there from the flight. */
static void lost_again(u32 view) {
    static u32 first, last;
    const u32 clock = ps2_r32(GAME_CLOCK), own = ps2_r32(GAME_CRAFT), kind = ps2_r8(view + 9u);
    float at[3], turn[3];
    if ((kind & 0x7Fu) != 0x1Au || view != ps2_r32(GAME_VIEWS) || !there(own) || ps2_r32(own + 0x4Cu) & FLIES || !ps2_cfg.scene_wrecks) return;
    if (kind & 0x80u || clock < last || clock > last + 10u) first = clock;
    last = clock;
    rv(own, at);
    rv(own + 0x10u, turn);
    lost(0, view, (float)(clock - first) / 60.0f, at, turn[0], ps2_r32(own + 0x4Cu) ? speed_of(own) : 0.0f);      /* what has hit the ground keeps its speed here */
    players[0].posed = 0;
}

/* Before func_0010D760(view). */
static int place(ps2_ctx *ctx, void *user) {
    u32 view = ctx->r[4].uw[0], ra = ctx->r[31].uw[0], n, own, pilot, kind, phase;
    float at[3], turn[3], lens, fast;
    ps2_camera *cam;
    (void)user;
    if (ra == 0x00176400u && there(view)) lost_again(view);
    if (ra < 0x0010CB80u || ra >= 0x0010D480u || !there(view)) return 0;
    n = (view - ps2_r32(GAME_VIEWS)) / VIEW_BYTES;
    if (n >= PLAYERS) return 0;
    players[n].posed = 0;
    own = ps2_r32(GAME_CRAFT + 4u * n);
    if (!there(own) || !there(pilot = ps2_r32(own + 0x44u))) return 0;

    cam = &players[n].cam;
    if (n == 0 && cloud_age < 1000) cloud_age++;
    ps2_camera_cloud(cam, n == 0 && cloud_age < 30 ? cloud_dense : 0.0f);
    ps2_camera_stall(cam, players[n].stall_age++ < 3 ? players[n].stall : 0.0f);
    ps2_camera_ground(cam, players[n].ground_age++ < 6 ? players[n].ground : 0.0f);
    ps2_camera_far_blast(cam, players[n].blast_age++ < 3 ? players[n].far_blast : 0.0f);
    ps2_camera_engine(cam, rf(pilot + 0x240u), players[n].burner_age++ < 3);
    rv(own, at);
    rv(own + 0x10u, turn);
    fast = speed_of(own);
    ps2_camera_step(cam, at, turn, fast);

    kind = ps2_r8(view + 9u);
    phase = ps2_r32(GAME_PHASE);
    phase = there(phase) ? ps2_r16(phase + 0xEu) : 0u;
    if (kind != PS2_CAMERA_NOSE) players[n].zoom = 0.0f;
    if (kind == 4u && !(ps2_r32(own + 0x4Cu) & FLIES) && ps2_cfg.scene_wrecks && ps2_r8(ps2_r32(GAME_VIEWS) + 0x1650u) < 2u) {
        lost(n, view, (float)(s32)ps2_r32(view + 0x430u) / 60.0f, at, turn[0], fast);
        return 0;
    }
    if (kind > PS2_CAMERA_BEHIND || phase == 0x14u || phase == 0x19u || phase == 0x1Bu) return 0;
    ps2_camera_look_at(cam, (int)kind, &players[n].pose);
    lens = rf(view + 0xB0u + 0x168u);
    players[n].size = lens > 1.0f ? rf(GAME_POINTERS - 0x7F3Cu) / lens : 1.0f;      /* 1 from the seat; outside less */
    if (kind == PS2_CAMERA_BEHIND) {
        const ps2_camera_pose *p = &players[n].pose;
        u32 model = ps2_r32(GAME_MODELS + 4u * n);
        float boom[3], off[3], lead[3], far, rest, size = players[n].size;
        if (!there(model)) return 0;
        rv(model, boom);
        rv(model + 0x10u, off);
        if (!(boom[2] < -1.0f)) return 0;
        far = -boom[2] * (1.0f + p->away);
        rest = fminf(-boom[1] / -boom[2], tanf(10.5f / DEG) * size);        /* never lower in the picture than this */
        off[1] += -boom[1] - rest * -boom[2] - far * (tanf(atanf(rest) + p->down * size / DEG) - rest);
        off[0] += far * tanf(p->left * size / DEG);
        boom[2] = -far;
        lead[0] = p->lead[0] * size / DEG;
        lead[1] = p->lead[1] * size / DEG;
        lead[2] = p->lead[2] / DEG;
        wv(view + 0x30u, off);
        wv(view + 0x50u, boom);
        wv(view + 0x60u, lead);
    }
    if (kind != PS2_CAMERA_COCKPIT) look(view);
    if (kind == PS2_CAMERA_NOSE) zoom(n, view, pilot);
    players[n].posed = 1;
    return 0;
}

/* Before func_001029E0(camera): both are worked out, and neither has its matrices yet. */
static int aim(ps2_ctx *ctx, void *user) {
    u32 view = ctx->r[4].uw[0] - 0x270u, ra = ctx->r[31].uw[0], n;
    float craft[3], t[3], by[3], shake[2];
    const ps2_camera_pose *p;
    int i;
    (void)user;
    if (ra < 0x0010CB80u || ra >= 0x0010D480u || !there(view)) return 0;
    n = (view - ps2_r32(GAME_VIEWS)) / VIEW_BYTES;
    if (n >= PLAYERS || view != ps2_r32(GAME_VIEWS) + n * VIEW_BYTES || !players[n].posed) return 0;
    players[n].posed = 0;
    p = &players[n].pose;
    rv(view + 0x20u, craft);
    by[0] = p->head * players[n].size;
    by[1] = by[2] = 0.0f;
    shake[0] = p->world[0] * players[n].size;
    shake[1] = p->world[1] * players[n].size;
    rv(view + 0xB0u + 0x10u, t);
    ps2_camera_bend(t, craft, by, shake);
    wv(view + 0xB0u + 0x10u, t);
    by[1] = -p->slide;
    by[2] = -p->lean;
    shake[0] = p->body[0] * players[n].size;
    shake[1] = p->body[1] * players[n].size;
    rv(view + 0x270u + 0x10u, t);
    ps2_camera_bend(t, craft, by, shake);
    wv(view + 0x270u + 0x10u, t);
    if (p->reach != 0.0f) {         /* this camera stands where the pilot's head is, seen from the aircraft */
        double a[3][3];
        ps2_camera_axes(craft, a);
        rv(view + 0x270u, t);
        for (i = 0; i < 3; i++) t[i] += (float)a[i][2] * p->reach * COCKPIT_METRE;
        wv(view + 0x270u, t);
    }
    return 0;
}

/* func_00257360: how strongly the controller rumbles.  Only the random throwing about of the
   cameras asks; the controller itself does not. */
static int still(ps2_ctx *ctx, void *user) {
    (void)user;
    ctx->f[0].f = 0.0f;
    return 1;
}

/* func_002576C8(player, what, , value): the controller should rumble.  The cannon, the
   afterburner, the air brake and a hard turn (2, 1, 0, 10) do not shake the picture. */
static int felt(ps2_ctx *ctx, void *user) {
    u32 n = ctx->r[4].uw[0], what = ctx->r[5].uw[0];
    float value = ctx->f[13].f;
    (void)user;
    if (n >= PLAYERS || !isfinite(value)) return 0;
    switch (what) {
    case 1: players[n].burner_age = 0; break;       /* not for the F-117 and the A-10, which have none */
    case 3:     /* wheels, or more, on the ground */
        players[n].ground = fminf(fmaxf(value / 16.0f, 0.0f), 1.0f);
        players[n].ground_age = 0;
        break;
    case 4: ps2_camera_blow(&players[n].cam, 0.9f); break;      /* hit */
    case 5: case 6: ps2_camera_blow(&players[n].cam, 1.4f); break;      /* touched something */
    case 7:     /* a huge explosion, far away: all of it up to 17.5, nothing from 67.5 */
        players[n].far_blast = fminf(fmaxf(1.0f - (value * 0.0005f - 17.5f) / 50.0f, 0.0f), 1.0f);
        players[n].blast_age = 0;
        break;
    case 8:     /* 1 down to 0 as it gets too slow to fly */
        value = fminf(fmaxf(1.0f - value, 0.0f), 1.0f);
        players[n].stall = 0.6f * value * value;
        players[n].stall_age = 0;
        break;
    case 9:
        players[n].stall = 1.0f;
        players[n].stall_age = 0;
        break;
    }
    return 0;
}

/* func_00219188(what, place): something is heard from there.  0 is an explosion on land, 1 one of
   an aircraft, 2 one in the water. */
static int heard(ps2_ctx *ctx, void *user) {
    u32 what = ctx->r[4].uw[0] & 0xFFu, at = ctx->r[5].uw[0], n;
    float p[3];
    (void)user;
    if (what > 2u || !there(at)) return 0;
    rv(at, p);
    for (n = 0; n < PLAYERS; n++) {
        const float *own = players[n].cam.at;
        float d = sqrtf((p[0] - own[0]) * (p[0] - own[0]) + (p[1] - own[1]) * (p[1] - own[1]) + (p[2] - own[2]) * (p[2] - own[2]));
        if (players[n].cam.any && isfinite(d)) ps2_camera_blast(&players[n].cam, d / METRE, what == 1u ? 0.7f : 1.0f);
    }
    return 0;
}

void ps2_hle_camera_attach(void) {
    static const char who[] = "ac4-camera";
    if (ps2_hook_before(0x0010D760u, place, NULL, 0, who) <= 0 || ps2_hook_before(0x001029E0u, aim, NULL, 0, who) <= 0
        || ps2_hook_replace(0x00257360u, still, NULL, 0, who) <= 0 || ps2_hook_before(0x002576C8u, felt, NULL, 0, who) <= 0
        || ps2_hook_before(0x00219188u, heard, NULL, 0, who) <= 0)
        ps2_log("camera: the game's functions were not found; its own camera stays");
}
