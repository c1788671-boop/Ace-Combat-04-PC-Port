/* Aircraft that are shot down: see ps2_wreck.h. */
#include "ps2_wreck.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

#define UNITS 4.92              /* game units in a metre */
#define TICK (1.0f / 60.0f)
#define PI 3.14159265f

typedef struct { float x, y, z; } vec;
static vec v3(float x, float y, float z) { return (vec){ x, y, z }; }
static vec add(vec a, vec b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static vec sub(vec a, vec b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static vec mul(vec a, float k) { return v3(a.x * k, a.y * k, a.z * k); }
static vec more(vec a, vec b, float k) { return v3(a.x + b.x * k, a.y + b.y * k, a.z + b.z * k); }
static float dot(vec a, vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static vec cross(vec a, vec b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static float size_of(vec a) { return sqrtf(dot(a, a)); }
static vec unit(vec a) { float n = size_of(a); return n > 1e-9f ? mul(a, 1.0f / n) : v3(0, 0, 1); }
static float mixf(float a, float b, float k) { return a + (b - a) * k; }
static float held(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
static float ease(float a, float b, float x) { x = held((x - a) / (b - a), 0.0f, 1.0f); return x * x * (3.0f - 2.0f * x); }

typedef struct { vec x, y, z; } frame;      /* where the model's right, down and nose point in the world */
static vec out_of(const frame *f, vec p) { return add(add(mul(f->x, p.x), mul(f->y, p.y)), mul(f->z, p.z)); }
static vec into(const frame *f, vec p) { return v3(dot(f->x, p), dot(f->y, p), dot(f->z, p)); }
static void turn_by(frame *f, vec spin) {               /* spin: around which axis of the world, how far */
    float a = size_of(spin), c, s;
    vec k, *axis[3] = { &f->x, &f->y, &f->z };
    int i;
    if (a < 1e-7f) return;
    k = mul(spin, 1.0f / a);
    c = cosf(a);
    s = sinf(a);
    for (i = 0; i < 3; i++) {
        vec p = *axis[i];
        *axis[i] = add(add(mul(p, c), mul(cross(k, p), s)), mul(k, dot(k, p) * (1.0f - c)));
    }
    f->z = unit(f->z);
    f->x = unit(more(f->x, f->z, -dot(f->x, f->z)));
    f->y = cross(f->z, f->x);
}

/* ---- chance, always the same for the same aircraft at the same place ---- */

static float rnd(u32 *s) { *s = *s * 1664525u + 1013904223u; return (float)(*s >> 8) * (1.0f / 16777216.0f); }
static float from_to(u32 *s, float a, float b) { return a + (b - a) * rnd(s); }
static vec any_way(u32 *s) {
    float z = from_to(s, -1.0f, 1.0f), a = from_to(s, 0.0f, 2.0f * PI), r = sqrtf(1.0f - z * z);
    return v3(r * cosf(a), r * sinf(a), z);
}
static float lot(int a, int b) {
    u32 x = (u32)(a & 0xFFFF) * 1597334673u, y = (u32)(b & 0xFFFF) * 3812015801u, n = (x ^ y) * 1597334673u;
    return (float)(n >> 8) * (1.0f / 16777216.0f);
}

/* How far the torn edge is off the plane of the cut, in metres.  Skin tears along its rivets: level pieces
   with steep steps between them, and smaller ones on those.  wreck.glsl has the same. */
static float steps(float a, int salt) {
    float cell = floorf(a), f = a - cell;
    int i = (int)cell;
    float wide = 0.10f + (lot(i, salt + 1) > 0.6f ? 0.6f * lot(i, salt + 2) : 0.0f);
    return mixf(lot(i, salt), lot(i + 1, salt), held((f - 1.0f + wide) / wide, 0.0f, 1.0f)) - 0.5f;
}
static float bend(float u, float v, float seed, float size) {      /* and over some metres it winds */
    float at = 0.36f * (u / size + 61.0f * seed + (v > 0.0f ? 23.0f : 0.0f)), cell = floorf(at), f = at - cell;
    return 1.7f * size * (mixf(lot((int)cell, 19), lot((int)cell + 1, 19), f * f * (3.0f - 2.0f * f)) - 0.5f);
}
static float tear(float u, float v, float seed, float size) {
    float at = u / size + 61.0f * seed + (v > 0.0f ? 23.0f : 0.0f);
    return bend(u, v, seed, size) + size * (0.8f * steps(at * 1.15f, 3) + 0.34f * steps(at * 4.7f, 7) + 0.12f * steps(at * 15.0f, 11));
}
#define TEAR 1.5f               /* so many times the size it never exceeds */

/* ---- models ---- */

#define TRIS 1536
#define PARTS 20
typedef struct { vec at, n; float s, t; } corner;
typedef struct {
    corner c[TRIS][3];
    u8 paint[TRIS], sheet[TRIS];        /* sheet: nothing behind it, so both of its sides are outside */
    u32 tris, checked;
    u64 paints;                         /* a bit for each that it has */
    vec low, high;
} mesh;

typedef struct {
    int used;
    u32 slot, seen, before, taken;      /* pictures: the last that showed it, the one before that, when its mesh was taken */
    u8 type;
    mesh m;
    vec part[2][PARTS], own[PARTS];     /* where parts with a place of their own were in those two; those in the mesh */
    u32 parts[2], owns;
    frame turn;
} known_craft;

#define KNOWN 40
static known_craft known[KNOWN];
static u32 picture;

/* ---- wrecks ---- */

#define RIMS 48
typedef struct {
    vec n, u, v;                /* across it, along it, and across both */
    float d, mid;               /* dot(n, p) = d; the middle of the section along v */
    float size, seed, open;     /* open: seconds after the hit */
    float burn, leak;           /* for so many seconds after that */
    float fire;                 /* how strongly, 0..1 */

    u8 from, to;                /* pieces */
    u8 ok, done, all;           /* all: whatever is beyond goes, connected or not */
    float in, up;               /* of what is nearer to the middle than in, or lower than up, nothing goes */
    struct { vec at, skin; u16 tri; u8 on[2]; } rim[RIMS];      /* on: the piece that has it beyond the cut, and before it */
    u32 rims;
} cut;
#define NOBODY 0xFFu            /* another cut has taken it away */

typedef struct {
    double at[3];               /* of its middle, from the wreck's home */
    vec speed, spin;            /* spin: radians a second, around axes of the world */
    frame turn;
    vec middle, flat;           /* in the aircraft's axes; flat: across its largest side */
    float round, slow, fall;    /* how large it is; how fast the air slows it, 1 / seconds; share of gravity */
    float soot, born;
    float down;                 /* for so many seconds it has been under the surface */
    u8 used, free, gone, from;
} piece;

typedef struct { u16 tri; u8 piece, cuts[2]; } bit;         /* cuts: 0 none, else 1 + 2 * which + (beyond it) */
#define BITS 2560
typedef struct { vec c[3], n; u8 piece, kind, cut, seed; } extra;
#define EXTRAS 2048
typedef struct {
    double at[3];
    vec speed, axis, c[6];      /* corners around its middle, in the aircraft's axes */
    vec n;
    frame turn;
    float st[6][2], spin, slow, round, age;
    u8 corners, paint, kind, used, seed;
} shard;
#define SHARDS 96

typedef struct {
    int used, follow, still, waiting;
    u32 slot, seed, oil, order, number; /* oil: chance has numbers of its own for that; number: its own, the same in a replay */
    u8 type, mine, crash;       /* mine: a player's own; crash: it was not shot down but has flown into the ground */
    float age, half, length, body, grown, glow;     /* body: half the width of the fuselage; grown: size against a fighter's */
    double home[3], was[3];
    double burst[3];            /* where it broke apart: there the air is full of oil */
    float mist;                 /* for so many seconds; 0: no longer */
    u32 wet;                    /* a bit for each camera that has got its share of that */
    float fire;                 /* how old it was when all of its fuel exploded */
    float over;                 /* how old it gets */
    u32 splashes;
    mesh m;
    vec own[PARTS];
    u32 owns;
    cut cuts[PS2_WRECK_CUTS];
    u32 ncuts;
    piece pieces[PS2_WRECK_PIECES];
    u32 npieces;
    bit bits[BITS];
    u32 nbits;
    extra extras[EXTRAS];
    u32 nextras;
    shard shards[SHARDS];
    struct { vec at, n; float r; } holes[PS2_WRECK_HOLES];
    u32 nholes;
} wreck;

static wreck wrecks[PS2_WRECK_MOST];
static ps2_wreck_world last;
static u8 torn[PS2_WRECK_OBJECTS];  /* for the game's thread: 1 it would break apart, 2 it has, 3 it had and its wreck is over */
static vec flew[PS2_WRECK_OBJECTS]; /* how fast each flies, metres a second; for a second after a sudden stop, how fast it did: the last step
                                       of a replay is as short as what was left of the way, and only some steps later the aircraft is gone */
static int started;
static u32 begun;

/* ---- what flies around ---- */

/* It reaches from where it left the piece to where the next one does: aside, by which that place moves on without it, and along,
   which is added as the air stops it.  whose: the wreck it comes from.  tongue: how far a flame is drawn out.  out: how far an explosion throws it; quick: in how
   many seconds it is there, and has its size; widen: how much of that it grows by with each second after.  next: seconds until the next one.  brief: it goes early, and those before and
   behind it in the trail stand in for it.  late: it burns longer, then goes out quickly, and its smoke stays.  made: of what; lit: a fire is beside it; earth: its colour. */
enum { SOOT, WATER, EARTH, LIT = 4 };         /* LIT goes with one of the others */
#define MADE(m) ((u32)(m) << 25)
typedef struct { double at[3]; vec speed, along, aside, out; float age, life, r0, grow, widen, cool, solid, slow, lift, tongue, quick, next, earth; u32 seed, whose; u8 used, trail, burst, brief, late, made, lit; } puff;
typedef struct { double at[3]; vec speed; float age, life, r, slow; u32 seed; u8 used, ran; } drop;       /* ran: out of a strand */
typedef struct { double at[3]; vec speed; float age, life, r, slow; u8 used; } spark;
typedef struct { double at[3]; vec speed; float r, knot, born; } bead;      /* r 0: no oil; knot: here it will gather, up to 1, or tear, down to -1 */
#define BEADS 36
typedef struct {
    bead b[BEADS];
    u32 head, beads;            /* head: the newest */
    vec root, aside;            /* on its piece, in the aircraft's axes; aside: metres a second, so that they spread out */
    vec lean, bend;             /* what is added to that: by each spurt, and right now, as no strand is quite straight */
    vec went;                   /* how fast its root was at the last step */
    float flow, r, far, age;    /* flow: for so many seconds; far: how long it gets */
    float turn, knot, to;       /* turn: seconds until this spurt is over, or the next one comes; knot goes on towards `to` */
    u8 used, piece, on;         /* on: some comes out right now */
    u16 wreck;
} strand;
typedef struct { double at[3]; vec speed, way; float age, life, far, r, earth; u32 seed; u8 used, made, lit; } jet;
typedef struct { double at[3]; vec speed; float age, life, r, slow; u32 seed; u8 used; } brand;    /* a burning fragment that leaves smoke behind */
typedef struct { double at[3]; vec speed, up; float age, size, slow; u32 seed; u8 used, lies; } flash;     /* the first moment of an explosion; lies: on a surface that faces up */
/* Where something has come down: foam on the water, a fire on land.  way, ahead: where the surface faces, and along it how that flew. */
typedef struct { double at[3]; vec way, ahead; float age, life, size; u32 seed, steps; u8 used, water, body; } site;
typedef struct { double at[3]; float age, size; u8 used, water; } thud;     /* its sound, on the way to the camera */

#define PUFFS 8192
#define BRIEF 1.1f      /* seconds; by then a trail is so wide that half of its puffs are enough */
#define DROPS 4096
#define SPARKS 1024
#define STRANDS 448
#define JETS 192
#define BRANDS 48
#define FLASHES 8
#define SITES 24
#define THUDS 16
#define SOUND 1050.0    /* metres a second: the game lets its explosions be heard three times as soon as they would be */
static puff puffs[PUFFS];
static drop drops[DROPS];
static spark sparks[SPARKS];
static strand strands[STRANDS];
static jet jets[JETS];
static brand brands[BRANDS];
static flash flashes[FLASHES];
static site sites[SITES];
static thud thuds[THUDS];
static u32 next_puff, next_drop, next_spark, next_strand, next_jet, next_brand, next_flash, next_thud;
static int (*surface)(double east, double north, ps2_land_spot *s);
/* A camera, and what is on its lens.  Split screen has two. */
typedef struct {
    double at[3], speed[3], now[3];         /* now: what the last two pictures say */
    int known;                              /* 1: where it is, 2: a first speed, 3: another one like that */
    u32 clock;                              /* of its last picture */
    struct { float much, age; u32 number; } splash;     /* oil */
} eye;
static eye eyes[2], *me = eyes;

void ps2_wreck_reset(void) {
    u32 i;
    if (!started) return;
    for (i = 0; i < KNOWN; i++) known[i].used = 0;
    for (i = 0; i < PS2_WRECK_MOST; i++) wrecks[i].used = 0;
    for (i = 0; i < PUFFS; i++) puffs[i].used = 0;
    for (i = 0; i < DROPS; i++) drops[i].used = 0;
    for (i = 0; i < SPARKS; i++) sparks[i].used = 0;
    for (i = 0; i < STRANDS; i++) strands[i].used = 0;
    for (i = 0; i < JETS; i++) jets[i].used = 0;
    for (i = 0; i < BRANDS; i++) brands[i].used = 0;
    for (i = 0; i < FLASHES; i++) flashes[i].used = 0;
    for (i = 0; i < SITES; i++) sites[i].used = 0;
    memset(flew, 0, sizeof flew);
    for (i = 0; i < THUDS; i++) thuds[i].used = 0;
    for (i = 0; i < PS2_WRECK_OBJECTS; i++) __atomic_store_n(&torn[i], 0, __ATOMIC_RELAXED);
    started = 0;
    next_puff = next_drop = next_spark = next_strand = next_jet = next_brand = next_flash = next_thud = 0;
    memset(eyes, 0, sizeof eyes);
}

void ps2_wreck_view(u32 which) { me = &eyes[which & 1u]; }

void ps2_wreck_ground(int (*at)(double, double, ps2_land_spot *)) { surface = at; }

static void below(double east, double north, ps2_land_spot *s) {
    if (surface && surface(east, north, s)) return;
    memset(s, 0, sizeof *s);
    s->way[2] = 1.0f;
    s->water = 1;
}

/* ---- the game's memory ---- */

#define GAME_TABLE 0x2A1F70u    /* pointers to its objects, which lie one after the other */
#define GAME_MISSION 0x4104F4u  /* a pointer; none while there is no mission */
#define GAME_CLOCK 0x4D15E0u    /* steps of the scene; stands still in a pause, and goes back with a new try, for the
                                   replay and with each round of that.  (The mission's own, at +0x24 of the above, stops
                                   for good when it is won or lost, and in replays.) */
#define GAME_STATE 0x4104A8u    /* a pointer; +0x0E: what is going on */
#define GAME_REPLAY 0x10u       /* from this number on it is the replay */
#define GAME_MAP 0x29F377u
#define GAME_BURSTS 0x4106B4u   /* a pointer; 0x30700 bytes on are its explosions, and after those a bit for each that is there */
#define OBJECT 0xA0u
#define BURST 0x40u

static float float_at(const u8 *p) { float v; memcpy(&v, p, 4); return v; }

#define NO_STEPS 99
#define STILL 5                 /* what stays in one place for so many readings is not on its way */
#define UNSEEN 255u             /* `gone` of what this round of the replay has not shown yet */
#define BESIDE 40.0             /* metres: an explosion that near to an aircraft is its own */
#define AT_IT 20.0              /* and one on the ground that near: when its nose touches that, its middle is still up to 15 above */

/* How many steps apart two places of something are that moves with that speed; NO_STEPS if it did not. */
static int steps_apart(const double from[3], const double to[3], const double speed[3]) {
    double fast = 0.0, along = 0.0, aside = 0.0, n;
    int k;
    for (k = 0; k < 3; k++) {
        fast += speed[k] * speed[k];
        along += (to[k] - from[k]) * speed[k];
    }
    if (fast < 30.0 * 30.0) return NO_STEPS;
    along *= 60.0 / fast;
    n = floor(along + 0.5);
    for (k = 0; k < 3; k++) {
        const double off = to[k] - from[k] - along * speed[k] / 60.0;
        aside += off * off;
    }
    if (fabs(along - n) > 0.2 || fabs(n) > 30.0 || aside > 0.04 / 3600.0 * fast * fmax(n * n, 1.0)) return NO_STEPS;
    return (int)n;
}

static u32 word_at(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }

/* Where its objects are; 0: no mission is flown. */
static u32 objects_of(const u8 *ram, int *replay) {
    const u32 table = word_at(ram + GAME_TABLE), mission = word_at(ram + GAME_MISSION), state = word_at(ram + GAME_STATE);
    u16 phase = 0;
    if (table < 0x100000u || table > 0x2000000u - PS2_WRECK_OBJECTS * OBJECT || mission < 0x100000u || mission > 0x1FFFF00u) return 0;
    if (state >= 0x100000u && state <= 0x1FFFF00u) memcpy(&phase, ram + state + 0x0Eu, 2);
    *replay = phase >= GAME_REPLAY;
    return table;
}

static void read_bursts(const u8 *ram, ps2_wreck_world *w) {
    static const float size[4] = { 0.5f, 1.0f, 1.0f, 1.8f };        /* of its four kinds, as the game draws them */
    const u32 at = word_at(ram + GAME_BURSTS) + 0x30700u;
    u32 i, k;
    const int there = at >= 0x100000u && at < 0x1FFE000u;
    for (i = 0; i < PS2_WRECK_BURSTS; i++) {
        const u8 *r = ram + at + i * BURST;
        float p[3];
        w->burst[i].number = 0;
        if (!there || !(word_at(ram + at + PS2_WRECK_BURSTS * BURST + 4u * (i / 32u)) >> i % 32u & 1u) || (r[0x28] & 0xBCu) != 0x80u) continue;
        for (k = 0; k < 3u; k++) p[k] = float_at(r + 4u * k);
        for (k = 0; k < 3u; k++) if (!isfinite(p[k]) || fabsf(p[k]) > 4e6f) break;
        if (k < 3u) continue;
        w->burst[i].at[0] = p[0] / UNITS;
        w->burst[i].at[1] = p[2] / UNITS;
        w->burst[i].at[2] = -p[1] / UNITS;
        w->burst[i].size = size[r[0x28] & 3u];
        w->burst[i].number = word_at(r + 0x2C) | 1u;
    }
}

/* Shot down, as the record of an aircraft says.  In a replay its hit points are what was left at the end. */
static int is_down(const u8 *r, int replay) {
    s16 hp;
    memcpy(&hp, r + 0x5E, 2);
    return replay ? word_at(r + 0x54) & 0x20000u || !(word_at(r + 0x4C) & 0x1000000u) : hp <= 0;
}

int ps2_wreck_takes(const u8 *ram, const float at[3], int down) {
    const float near = (float)((down ? AT_IT : BESIDE) * UNITS);
    int replay, may = 0;
    u32 i, k, table;
    if (!ram || !(table = objects_of(ram, &replay))) return 0;
    for (i = 0; i < PS2_WRECK_OBJECTS; i++) {
        const u8 *r = ram + table + i * OBJECT, is = __atomic_load_n(&torn[i], __ATOMIC_RELAXED);
        float gap = 0.0f;
        if (!is || is == 3u || r[0x6A] > 1u) continue;
        for (k = 0; k < 3u; k++) gap += (float_at(r + 4u * k) - at[k]) * (float_at(r + 4u * k) - at[k]);
        if (!(gap < near * near)) continue;
        if (is == 2u || down || is_down(r, replay)) return 1;       /* a replay takes it away only some steps after it has hit the ground */
        may = -1;
    }
    return may;
}

int ps2_wreck_torn(const u8 *ram, u32 record) {
    int replay;
    u32 table, i;
    if (!ram || !(table = objects_of(ram, &replay))) return 0;
    i = (record & 0x1FFFFFFu) - table;
    if (i % OBJECT || i / OBJECT >= PS2_WRECK_OBJECTS) return 0;
    return __atomic_load_n(&torn[i / OBJECT], __ATOMIC_RELAXED) && is_down(ram + table + i, replay);
}

u32 ps2_wreck_placed(const u8 *ram, double (*at)[3], u32 most) {
    u32 table, i, n = 0;
    int replay;
    if (!ram || !(table = objects_of(ram, &replay)) || table > 0x2000000u - 256u * OBJECT) return 0;
    for (i = 0; i < 256u && n < most; i++) {
        const u8 *r = ram + table + i * OBJECT;
        const float x = float_at(r), y = float_at(r + 4), z = float_at(r + 8);
        if (!r[0x69] || !isfinite(x + y + z) || fabsf(x) + fabsf(y) + fabsf(z) > 4e6f || (x == 0.0f && z == 0.0f)) continue;
        at[n][0] = x / UNITS;
        at[n][1] = z / UNITS;
        at[n++][2] = -y / UNITS;
    }
    return n;
}

void ps2_wreck_read(const u8 *ram, ps2_wreck_world *w) {
    u32 table, i, k, now, key, votes[31] = {0};
    int replay, same;
    w->count = 0;
    if (!ram || !(table = objects_of(ram, &replay))) return;
    now = word_at(ram + GAME_CLOCK);
    key = table ^ (u32)ram[GAME_MAP] << 24 ^ (u32)replay;
    same = key == w->key && now >= w->game;
    if (!same) { w->scene++; w->lead = 0; }
    for (i = 0; i < PS2_WRECK_OBJECTS; i++) {
        const u8 *r = ram + table + i * OBJECT;
        const u32 is = word_at(r + 0x4C), how = word_at(r + 0x54);
        ps2_wreck_object *o = &w->object[i];
        const int before = same && o->kind <= 1u && o->type == r[0x69];
        const double was[3] = { o->at[0], o->at[1], o->at[2] };
        float v[9];
        double ca, sa, cb, sb, cc, sc;
        int come;
        s16 hp;
        memcpy(&hp, r + 0x5E, 2);
        if (!replay) o->hp = hp > 0 ? hp : 0;
        else {      /* there the hit points are what was left at the end: 0 for all that were shot down */
            if (key != w->key) o->hp = 0;
            if (!same) o->gone = UNSEEN;
            if (how & 0x20000u) {                       /* it falls */
                const int moves = (is & 0x31000000u) && fabsf(float_at(r + 32)) + fabsf(float_at(r + 36)) + fabsf(float_at(r + 40)) > 0.0f;
                /* and did so when this began: it is whole for some readings, as not each gets into a picture, and then breaks apart */
                if (o->gone == UNSEEN ? moves : o->gone > UNSEEN - 6u) o->gone--;
                o->hp = o->gone < UNSEEN && o->gone > UNSEEN - 6u;
            }
            else if (is & 0x1000000u) { o->hp = 1; o->gone = 0; }
            else if (o->hp && !hp && !is) {             /* taken away; now and then it says so for one picture */
                o->gone = o->gone > UNSEEN - 9u ? 1u : (u8)(o->gone + 1u);
                if (o->gone > 3u) o->hp = 0;
            }
        }
        o->type = r[0x69];
        o->kind = r[0x6A];
        if (o->kind > 1u || (!o->hp && !o->type)) { o->kind = 0xFF; o->hp = 0; o->gone = 0; o->still = 255; continue; }
        for (k = 0; k < 3u; k++) {
            v[k] = float_at(r + 4u * k);
            v[3u + k] = float_at(r + 16u + 4u * k);
            v[6u + k] = float_at(r + 32u + 4u * k);
        }
        for (k = 0; k < 9u; k++) if (!isfinite(v[k]) || fabsf(v[k]) > 4e6f) break;
        if (k < 9u) { o->kind = 0xFF; o->hp = 0; o->still = 255; continue; }
        o->at[0] = v[0] / UNITS;        /* the game has x east, y down, z north */
        o->at[1] = v[2] / UNITS;
        o->at[2] = -v[1] / UNITS;
        o->speed[0] = v[6] * 60.0 / UNITS;
        o->speed[1] = v[8] * 60.0 / UNITS;
        o->speed[2] = -v[7] * 60.0 / UNITS;
        /* those that come later in the mission wait somewhere, with a speed, and have no say */
        come = before ? steps_apart(was, o->at, o->speed) : NO_STEPS;
        if (come < 0 || come > 30) o->still = STILL;
        else if (come) o->still = 0;
        else if (now != w->game && o->still < STILL) o->still++;
        if (o->still < STILL) votes[come] += o->kind ? 3u : 1u;
        ca = cos(v[3]); sa = sin(v[3]); cb = cos(v[4]); sb = sin(v[4]); cc = cos(v[5]); sc = sin(v[5]);
        o->turn[0][0] = (float)(cb * cc + sb * sa * sc); o->turn[0][1] = (float)(-sb * cc + cb * sa * sc); o->turn[0][2] = (float)(-ca * sc);
        o->turn[1][0] = (float)(-cb * sc + sb * sa * cc); o->turn[1][1] = (float)(sb * sc + cb * sa * cc); o->turn[1][2] = (float)(-ca * cc);
        o->turn[2][0] = (float)(sb * ca); o->turn[2][1] = (float)(cb * ca); o->turn[2][2] = (float)sa;
        w->count = i + 1u;
    }
    if (same && now - w->game < 600u) {
        /* The game goes on while this is read: now and then its clock is a step ahead of the aircraft, or behind
           them.  What counts is how far they have come. */
        const int steps = (int)(now - w->game);
        int come = steps, n;
        u32 all = 0;
        for (i = 0; i < 31u; i++) all += votes[i];
        for (n = steps - 1; n <= steps + 1; n++) if (n >= 0 && n < 31 && votes[n] > (come < 31 ? votes[come] : 0u)) come = n;
        if (w->lead + come - steps > 2 || w->lead + come - steps < -2) come = steps;
        w->lead = all ? w->lead + come - steps : 0;
        w->clock += (u32)come;
    }
    read_bursts(ram, w);
    w->key = key;
    w->game = now;
}

void ps2_wreck_between(const ps2_wreck_world *then, const ps2_wreck_world *now, double t, ps2_wreck_world *w) {
    u32 i;
    int j, k;
    *w = *then;
    if (then->scene != now->scene) return;
    w->clock += (u32)(t * (now->clock - then->clock) + 0.5);
    for (i = 0; i < then->count && i < now->count; i++) {
        ps2_wreck_object *o = &w->object[i];
        const ps2_wreck_object *to = &now->object[i];
        if (o->kind > 1u || to->kind != o->kind || to->type != o->type) continue;
        for (j = 0; j < 3; j++) {
            vec axis = v3(mixf(o->turn[j][0], to->turn[j][0], (float)t), mixf(o->turn[j][1], to->turn[j][1], (float)t), mixf(o->turn[j][2], to->turn[j][2], (float)t));
            o->at[j] += t * (to->at[j] - o->at[j]);
            o->speed[j] += t * (to->speed[j] - o->speed[j]);
            axis = unit(axis);
            for (k = 0; k < 3; k++) o->turn[j][k] = ((float *)&axis)[k];
        }
    }
}

/* ---- taking the models down ---- */

/* One model of the picture, put into the aircraft's axes. */
static void take(const ps2_model_list *l, const ps2_model *m, const frame *turned, vec off, mesh *to, int (*paint)(u32)) {
    u32 j, k, c;
    int look = -1;
    for (j = 0; j < m->count; j++) {
        const ps2_model_strip *s = &l->strip[m->first + j];
        const ps2_model_corner *q = &l->corner[s->first];
        if (s->draw) { int own = paint(s->draw); if (own >= 0) look = own; }
        if (look < 0) continue;
        for (k = 2; k < s->count && to->tris < TRIS; k++) {
            corner *o = to->c[to->tris];
            for (c = 0; c < 3u; c++) {
                const ps2_model_corner *p = &q[k - 2u + c];
                vec at = mul(v3(p->at[0], p->at[1], p->at[2]), (float)(1.0 / UNITS)), n = v3(p->normal[0], p->normal[1], p->normal[2]);
                o[c].at = add(out_of(turned, at), off);
                o[c].n = out_of(turned, n);
                o[c].s = p->s;
                o[c].t = p->t;
            }
            if (size_of(cross(sub(o[1].at, o[0].at), sub(o[2].at, o[0].at))) < 1e-5f) continue;
            to->paint[to->tris] = (u8)look;
            to->paints |= 1ull << look;
            to->sheet[to->tris++] = 0;
        }
    }
}

static void bound(mesh *m) {
    u32 i, c;
    m->low = v3(1e9f, 1e9f, 1e9f);
    m->high = v3(-1e9f, -1e9f, -1e9f);
    m->checked = 0;
    for (i = 0; i < m->tris; i++) for (c = 0; c < 3u; c++) {
        vec p = m->c[i][c].at;
        m->low = v3(fminf(m->low.x, p.x), fminf(m->low.y, p.y), fminf(m->low.z, p.z));
        m->high = v3(fmaxf(m->high.x, p.x), fmaxf(m->high.y, p.y), fmaxf(m->high.z, p.z));
    }
}

/* Whether there is another surface behind a triangle, a few of them at a time. */
static void sheets(mesh *m, u32 many) {
    for (; many && m->checked < m->tris; many--, m->checked++) {
        const corner *c = m->c[m->checked];
        vec n = unit(add(add(c[0].n, c[1].n), c[2].n)), from = mul(add(add(c[0].at, c[1].at), c[2].at), 1.0f / 3.0f);
        u32 i;
        for (i = 0; i < m->tris; i++) {
            const corner *o = m->c[i];
            vec e = sub(o[1].at, o[0].at), f = sub(o[2].at, o[0].at), p, q, r;
            float det, a, b, far;
            if (i == m->checked || dot(o[0].n, n) > 0.2f) continue;
            p = cross(n, f);
            det = dot(e, p);
            if (fabsf(det) < 1e-9f) continue;
            r = sub(from, o[0].at);
            a = dot(r, p) / det;
            if (a < -0.02f || a > 1.02f) continue;
            q = cross(r, e);
            b = dot(n, q) / det;
            if (b < -0.02f || a + b > 1.02f) continue;
            far = -dot(f, q) / det;     /* against the normal */
            if (far > -0.03f && far < 6.0f) break;
        }
        m->sheet[m->checked] = i == m->tris;
    }
}

static known_craft *known_of(u32 slot, u8 type) {
    u32 i;
    for (i = 0; i < KNOWN; i++) if (known[i].used && known[i].slot == slot && known[i].type == type) return &known[i];
    return NULL;
}

/* ---- tearing one apart ---- */

static vec middle_of(const corner *c) { return mul(add(add(c[0].at, c[1].at), c[2].at), 1.0f / 3.0f); }
static float area_of(const corner *c) { return 0.5f * size_of(cross(sub(c[1].at, c[0].at), sub(c[2].at, c[0].at))); }

/* How wide it is, and where its fuselage ends. */
static void measure(wreck *w) {
    enum { ACROSS = 32, LONG = 64 };
    static u8 there[ACROSS][LONG];
    const mesh *m = &w->m;
    u32 i, a, b, x, full = 0;
    w->half = fmaxf(fmaxf(-m->low.x, m->high.x), 1.0f);
    w->length = fmaxf(m->high.z - m->low.z, 1.0f);
    w->grown = powf(held(w->half / 5.0f, 0.8f, 6.0f), 0.6f);
    memset(there, 0, sizeof there);
    for (i = 0; i < m->tris; i++) {
        const corner *c = m->c[i];
        const u32 n = 24;
        for (a = 0; a <= n; a++) for (b = 0; a + b <= n; b++) {
            float p = (float)a / n, q = (float)b / n, r = 1.0f - p - q;
            float px = fabsf(c[0].at.x * p + c[1].at.x * q + c[2].at.x * r), pz = c[0].at.z * p + c[1].at.z * q + c[2].at.z * r;
            u32 gx = (u32)held(px / w->half * ACROSS, 0.0f, ACROSS - 1.0f), gz = (u32)held((pz - m->low.z) / w->length * LONG, 0.0f, LONG - 1.0f);
            there[gx][gz] = 1;
        }
    }
    w->body = 0.0f;
    for (x = 0; x < ACROSS; x++) {
        u32 sum = 0;
        for (b = 0; b < LONG; b++) sum += there[x][b];
        if (sum > full) full = sum;
        if (x && sum < 0.62f * full) break;
        w->body = (x + 1.0f) / ACROSS * w->half;
    }
    if (w->body > 0.6f * w->half) w->body = 0.25f * w->half;        /* all wing */
}

static cut *new_cut(wreck *w, vec n, float d, vec along, float size, float open) {
    cut *c;
    if (w->ncuts >= PS2_WRECK_CUTS) return NULL;
    c = &w->cuts[w->ncuts++];
    memset(c, 0, sizeof *c);
    c->n = unit(n);
    c->u = unit(more(along, c->n, -dot(along, c->n)));
    c->v = cross(c->n, c->u);
    c->d = d;
    c->size = size;
    c->in = -1.0f;
    c->up = 1e9f;
    c->seed = rnd(&w->seed);
    c->open = open;
    c->burn = from_to(&w->seed, 4.0f, 9.0f);
    c->fire = w->ncuts == 1u ? 1.0f : from_to(&w->seed, 0.35f, 0.6f);      /* the hit burns most */
    c->leak = from_to(&w->seed, 3.0f, 6.0f);
    return c;
}

/* A cut through a wing at x, slanted: on the line at z the plane passes x. */
static void cut_wing(wreck *w, float side, float part, float size, float open) {
    float x = side * mixf(w->body, w->half, part), lean = from_to(&w->seed, -0.45f, 0.45f);
    vec n = unit(v3(side, from_to(&w->seed, -0.12f, 0.12f), lean)), at = v3(x, 0.0f, 0.0f);
    float z = 0.0f, all = 0.0f;
    cut *c;
    u32 i;
    for (i = 0; i < w->m.tris; i++) {       /* the middle of the wing there */
        vec p = middle_of(w->m.c[i]);
        float a = area_of(w->m.c[i]) * held(1.0f - fabsf(p.x - x) / (0.35f * w->half), 0.0f, 1.0f);
        z += a * p.z;
        all += a;
    }
    at.z = all > 0.0f ? z / all : 0.0f;
    c = new_cut(w, n, dot(n, at), v3(0, 0, 1), size, open);
    if (c) c->in = 0.9f * w->body;
}

/* A cut through the fin, or through both. */
static void cut_fin(wreck *w, float part, float size, float open) {
    const float top = w->m.low.y;
    vec n = unit(v3(from_to(&w->seed, -0.1f, 0.1f), -1.0f, from_to(&w->seed, -0.35f, 0.35f))), at = v3(0, 0, 0);
    float all = 0.0f, back = 0.0f, up;
    cut *c;
    u32 i, k;
    for (i = 0; i < w->m.tris; i++) {
        vec p = middle_of(w->m.c[i]);
        float a = area_of(w->m.c[i]);
        if (p.y > 0.45f * top) continue;
        at = more(at, p, a);
        all += a;
    }
    if (all <= 0.0f) return;
    at = mul(at, 1.0f / all);
    for (i = 0; i < w->m.tris; i++) for (k = 0; k < 3u; k++)        /* the canopy and the back stay */
        if (w->m.c[i][k].at.z > at.z + 0.2f * w->length) back = fminf(back, w->m.c[i][k].at.y);
    up = fminf(0.3f * top, 1.08f * back);
    if (up < 0.72f * top) return;
    at.y = fminf(part * top, mixf(up, top, 0.25f));
    c = new_cut(w, n, dot(n, at), v3(0, 0, 1), size, open);
    if (c) c->up = up;
}

static void plan(wreck *w) {
    u32 *s = &w->seed;
    const mesh *m = &w->m;
    float side = rnd(s) < 0.5f ? -1.0f : 1.0f, size = 0.50f * w->grown, fin = -m->low.y;
    vec slant;
    cut *c;
    if (w->half < 11.0f) {
        cut_wing(w, side, from_to(s, 0.06f, 0.36f), size, 0.0f);
        cut_wing(w, -side, from_to(s, 0.48f, 0.74f), size, rnd(s) < 0.5f ? 0.0f : from_to(s, 0.35f, 1.1f));
        if (fin > 0.10f * w->length && rnd(s) < 0.6f) cut_fin(w, from_to(s, 0.45f, 0.62f), 0.8f * size, from_to(s, 0.1f, 0.8f));
        slant = v3(from_to(s, -0.3f, 0.3f), from_to(s, -0.3f, 0.3f), -1.0f);
        if (rnd(s) < 0.55f) {
            c = new_cut(w, slant, -(m->low.z + from_to(s, 0.20f, 0.32f) * w->length), v3(1, 0, 0), 1.2f * size, from_to(s, 1.2f, 2.4f));
            if (c) c->all = 1;
        } else if (rnd(s) < 0.6f) {
            c = new_cut(w, mul(slant, -1.0f), m->high.z - from_to(s, 0.30f, 0.40f) * w->length, v3(1, 0, 0), 1.2f * size, from_to(s, 1.2f, 2.6f));
            if (c) c->all = 1;
        }
    } else {
        cut_wing(w, side, from_to(s, 0.40f, 0.62f), size, 0.0f);
        cut_wing(w, -side, from_to(s, 0.50f, 0.78f), size, from_to(s, 0.7f, 1.8f));
        slant = v3(from_to(s, -0.3f, 0.3f), from_to(s, -0.3f, 0.3f), -1.0f);
        c = new_cut(w, slant, -(m->low.z + from_to(s, 0.20f, 0.30f) * w->length), v3(1, 0, 0), 1.2f * size, from_to(s, 1.7f, 3.2f));
        if (c) c->all = 1;
        cut_wing(w, side, from_to(s, 0.02f, 0.12f), size, from_to(s, 2.6f, 4.2f));
    }
}

static void put_extra(wreck *w, vec a, vec b, vec c, vec n, u8 piece, u8 kind, u32 cutno) {
    extra *e;
    if (w->nextras >= EXTRAS) return;
    e = &w->extras[w->nextras++];
    e->c[0] = a; e->c[1] = b; e->c[2] = c;
    e->n = n;
    e->piece = piece; e->kind = kind; e->cut = (u8)cutno; e->seed = (u8)(rnd(&w->seed) * 63.0f);
}

/* A bar with four sides and a slanted end. */
static void put_bar(wreck *w, vec a, vec b, vec up, float thick, float high, float slant, u8 piece, u32 cutno) {
    vec along = unit(sub(b, a)), side = unit(cross(along, up)), top = unit(cross(side, along)), q[8];
    int i;
    for (i = 0; i < 4; i++) {
        float s = i & 1 ? 0.5f : -0.5f, t = i & 2 ? 0.5f : -0.5f;
        vec off = add(mul(side, s * thick), mul(top, t * high));
        q[i] = add(a, off);
        q[i + 4] = more(add(b, off), along, t * slant);
    }
    {   static const u8 side_of[4][4] = { { 0, 1, 5, 4 }, { 1, 3, 7, 5 }, { 3, 2, 6, 7 }, { 2, 0, 4, 6 } };
        const vec n[4] = { mul(top, -1.0f), side, top, mul(side, -1.0f) };
        for (i = 0; i < 4; i++) {
            const u8 *f = side_of[i];
            put_extra(w, q[f[0]], q[f[1]], q[f[2]], n[i], piece, PS2_WRECK_METAL, cutno);
            put_extra(w, q[f[0]], q[f[2]], q[f[3]], n[i], piece, PS2_WRECK_METAL, cutno);
        }
    }
    put_extra(w, q[4], q[5], q[7], along, piece, PS2_WRECK_METAL, cutno);
    put_extra(w, q[4], q[7], q[6], along, piece, PS2_WRECK_METAL, cutno);
}

/* What is seen in a tear: ribs, spars, stringers, and skin that is bent outwards.  way: +1 on the side that the
   plane's normal leaves, -1 on the other. */
#define BINS 14
static vec wall(const cut *c, float in, float u, float low, float high, float v) {       /* so far in, where the skin above and below is torn */
    float a = bend(u, low - c->mid, c->seed, c->size), b = bend(u, high - c->mid, c->seed, c->size);
    return add(add(mul(c->n, c->d - in + mixf(a, b, held((v - low) / fmaxf(high - low, 0.01f), 0.0f, 1.0f))), mul(c->u, u)), mul(c->v, v));
}
static void dress(wreck *w, u32 no, float way, u8 piece, const float *low, const float *high, float u0, float u1) {
    const cut *c = &w->cuts[no];
    u32 *s = &w->seed, i, bars;
    const float deep = 0.62f * c->size, wide = u1 - u0;
    float tall = 0.0f;
    vec out = mul(c->n, way);
    int round_;
    if (wide < 0.05f) return;
    for (i = 0; i < BINS; i++) tall = fmaxf(tall, high[i] - low[i]);
    round_ = tall > 0.4f * wide;
#define AT(k, b, v) wall(c, way * deep, u0 + wide * (float)(k) / (BINS - 1), low[b], high[b], v)
    for (i = 0; i + 1u < BINS; i++) {
        vec a = AT(i, i, low[i]), b = AT(i, i, high[i]), d = AT(i + 1, i + 1, low[i + 1]), e = AT(i + 1, i + 1, high[i + 1]);
        put_extra(w, a, b, e, out, piece, PS2_WRECK_RIB, no);
        put_extra(w, a, e, d, out, piece, PS2_WRECK_RIB, no);
    }
    if (!round_) for (i = 0; i < 2u; i++) {         /* spars */
        float k = (i ? from_to(s, 0.58f, 0.74f) : from_to(s, 0.22f, 0.36f)) * (BINS - 1), h;
        u32 b = (u32)k;
        float reach = c->size * (rnd(s) < 0.5f ? from_to(s, -0.2f, 0.3f) : from_to(s, 0.4f, 1.5f));
        vec from, to;
        h = fmaxf(0.9f * (high[b] - low[b]), 0.05f);
        from = AT(k, b, 0.5f * (high[b] + low[b]));
        to = more(more(from, out, deep + reach), c->u, from_to(s, -0.1f, 0.1f) * c->size);
        put_bar(w, from, to, c->v, 0.05f * w->grown, h, from_to(s, -0.6f, 0.6f) * c->size, piece, no);
    }
    bars = round_ ? 11u : 7u;
    for (i = 0; i < bars; i++) {                    /* stringers under the skin, pipes and cables between them */
        float k = from_to(s, 0.04f, 0.96f) * (BINS - 1), thick = from_to(s, 0.02f, 0.045f) * w->grown, v, reach = c->size * from_to(s, -0.3f, 1.0f);
        u32 b = (u32)k;
        vec from, knee, to;
        int inside = round_ && i > 7u;
        v = inside ? mixf(low[b], high[b], from_to(s, 0.25f, 0.75f)) : i & 1u ? low[b] + thick : high[b] - thick;
        if (inside) thick *= 2.6f;
        from = AT(k, b, v);
        knee = more(from, out, 0.6f * (deep + reach));
        to = more(add(knee, mul(c->v, from_to(s, -0.22f, 0.22f) * c->size)), out, 0.4f * (deep + reach));
        to = more(to, c->u, from_to(s, -0.22f, 0.22f) * c->size);
        put_bar(w, from, knee, c->v, thick, thick, 0.0f, piece, no);
        put_bar(w, knee, to, c->v, 0.85f * thick, 0.85f * thick, 0.0f, piece, no);
    }
#undef AT
    for (i = 0; i < 13u && c->rims; i++) {          /* skin */
        const u32 r = (u32)(rnd(s) * 0.9999f * (float)c->rims);
        vec skin = c->rim[r].skin, e = unit(more(c->n, skin, -dot(c->n, skin))), t = unit(cross(skin, e)), p, q, d1, d2;
        float u = dot(c->u, c->rim[r].at), v = dot(c->v, c->rim[r].at) - c->mid, off = tear(u, v, c->seed, c->size);
        float broad = from_to(s, 0.12f, 0.34f) * c->size, far = from_to(s, 0.15f, 0.55f) * c->size, bend, curl, up = rnd(s) < 0.65f ? 1.0f : -1.0f;
        if (fabsf(dot(c->n, skin)) > 0.8f) continue;
        bend = from_to(s, 0.25f, 0.95f) * up;
        curl = bend + from_to(s, 0.4f, 1.1f) * up;
        e = mul(e, way);
        p = more(c->rim[r].at, e, way * off - 0.03f);
        d1 = add(mul(e, cosf(bend)), mul(skin, sinf(bend)));
        d2 = add(mul(e, cosf(curl)), mul(skin, sinf(curl)));
        q = more(more(p, d1, 0.55f * far), t, from_to(s, -0.2f, 0.2f) * broad);
        {   vec a0 = more(p, t, -broad), a1 = more(p, t, broad), b0 = more(q, t, -broad * from_to(s, 0.5f, 0.95f)), b1 = more(q, t, broad * from_to(s, 0.5f, 0.95f));
            vec tip = more(more(q, d2, 0.45f * far), t, from_to(s, -0.7f, 0.7f) * broad);
            vec n1 = cross(d1, t), n2 = cross(d2, t);
            if (dot(n1, skin) < 0.0f) { n1 = mul(n1, -1.0f); n2 = mul(n2, -1.0f); }
            put_extra(w, a0, a1, b1, n1, piece, PS2_WRECK_METAL, no);
            put_extra(w, a0, b1, b0, n1, piece, PS2_WRECK_METAL, no);
            put_extra(w, b0, b1, tip, n2, piece, PS2_WRECK_METAL, no);
        }
    }
}

/* A place at the torn edge, so far in on the side of the piece. */
static vec edge_of(const cut *c, u32 r, int stump, float in) {
    const vec at = c->rim[r].at;
    return more(at, c->n, tear(dot(c->u, at), dot(c->v, at) - c->mid, c->seed, c->size) + (stump ? -in : in));
}

/* Which piece has a place at an edge once all has come off: a wing's stump may go with the tail. */
static void share_edges(wreck *w) {
    static u16 first[TRIS], next[BITS];
    u32 i, r, no;
    int stump, k;
    memset(first, 0xFF, sizeof first);
    for (i = w->nbits; i--;) next[i] = first[w->bits[i].tri], first[w->bits[i].tri] = (u16)i;
    for (no = 0; no < w->ncuts; no++) for (r = 0; r < w->cuts[no].rims; r++) for (stump = 0; stump < 2; stump++) {
        cut *c = &w->cuts[no];
        const vec p = edge_of(c, r, stump, 0.1f);
        c->rim[r].on[stump] = NOBODY;
        for (i = first[c->rim[r].tri]; i != 0xFFFFu; i = next[i]) {
            const bit *b = &w->bits[i];
            for (k = 0; k < 2; k++) if (b->cuts[k]) {
                const cut *o = &w->cuts[(b->cuts[k] - 1u) >> 1];
                const float off = dot(o->n, p) - o->d - tear(dot(o->u, p), dot(o->v, p) - o->mid, o->seed, o->size);
                if ((b->cuts[k] - 1u) & 1u ? off < 0.0f : off > 0.0f) break;
            }
            if (k == 2) { c->rim[r].on[stump] = b->piece; break; }
        }
    }
}

/* Goes along the cuts and hands every triangle to its pieces.  Those that a tear runs through belong to both,
   and wreck.glsl leaves out what is on the other side. */
static void carve(wreck *w) {
    enum { SEAMS = 192 };
    static u8 state[BITS], could[BITS], tried[BITS];    /* 1: reaches beyond the cut, 2: connected with what comes off */
    static float beyond[BITS][3];
    static u32 weld[TRIS][3], head[4096], next[3 * TRIS];
    static u8 wet[3 * TRIS];
    const mesh *m = &w->m;
    u32 i, k, c, points = 0;
    w->nbits = w->nextras = 0;
    w->npieces = 1;
    for (i = 0; i < m->tris && w->nbits < BITS; i++) w->bits[w->nbits++] = (bit){ (u16)i, 0, { 0, 0 } };
    /* corners at the same place are one point */
    memset(head, 0xFF, sizeof head);
    for (i = 0; i < m->tris; i++) for (k = 0; k < 3u; k++) {
        vec p = m->c[i][k].at;
        int q[3] = { (int)lrintf(p.x * 64.0f), (int)lrintf(p.y * 64.0f), (int)lrintf(p.z * 64.0f) };
        u32 h = ((u32)q[0] * 73856093u ^ (u32)q[1] * 19349663u ^ (u32)q[2] * 83492791u) >> 7 & 4095u, at;
        for (at = head[h]; at != 0xFFFFFFFFu; at = next[at])
            if (size_of(sub(m->c[at / 3u][at % 3u].at, p)) < 0.012f) break;
        if (at == 0xFFFFFFFFu) {
            next[3u * i + k] = head[h];
            head[h] = 3u * i + k;
            weld[i][k] = points++;
        } else weld[i][k] = weld[at / 3u][at % 3u];
    }
    for (c = 0; c < w->ncuts; c++) {
        cut *z = &w->cuts[c];
        const float band = TEAR * z->size + 0.05f;
        struct { vec a, b; u16 tri; } seam[SEAMS];
        struct span { float a, b, v; u32 which; } span[SEAMS];
        float far = 0.0f, low[BINS], high[BINS], u0 = 1e9f, u1 = -1e9f, v0 = 0.0f, all = 0.0f;
        u32 seams = 0, spans = 0, was = w->nbits, in = 0, round_;
        z->ok = 0;
        z->rims = 0;
        z->from = 0;
        if (w->npieces >= PS2_WRECK_PIECES) break;
        for (i = 0; i < w->nbits; i++) {
            const corner *q = m->c[w->bits[i].tri];
            for (k = 0; k < 3u; k++) beyond[i][k] = dot(z->n, q[k].at) - z->d;
            for (k = 0; k < 3u && w->bits[i].piece == z->from; k++) far = fmaxf(far, beyond[i][k]);
        }
        if (far < band) continue;
        for (i = 0; i < w->nbits; i++) {        /* the plane runs through several things: which spans are they on */
            const corner *q = m->c[w->bits[i].tri];
            const float *b = beyond[i];
            float e[2][2];
            u32 n = 0;
            if (w->bits[i].piece != z->from) continue;
            for (k = 0; k < 3u && n < 2u; k++) {
                const u32 j = (k + 1u) % 3u;
                vec p;
                if ((b[k] > 0.0f) == (b[j] > 0.0f)) continue;
                p = add(q[k].at, mul(sub(q[j].at, q[k].at), b[k] / (b[k] - b[j])));
                e[n][0] = dot(z->u, p);
                e[n++][1] = dot(z->v, p);
            }
            if (n < 2u || spans >= SEAMS) continue;
            span[spans].a = fminf(e[0][0], e[1][0]);
            span[spans].b = fmaxf(e[0][0], e[1][0]);
            span[spans].v = 0.5f * (e[0][1] + e[1][1]);
            span[spans++].which = i;
        }
        if (!spans) continue;
        for (i = 1; i < spans; i++) for (k = i; k && span[k].a < span[k - 1u].a; k--) { struct span s = span[k]; span[k] = span[k - 1u]; span[k - 1u] = s; }
        for (i = 0; i < w->nbits; i++) {
            vec p = middle_of(m->c[w->bits[i].tri]);
            could[i] = w->bits[i].piece == z->from && (beyond[i][0] > -band || beyond[i][1] > -band || beyond[i][2] > -band)
                    && fabsf(p.x) > z->in && p.y < z->up;
            state[i] = could[i] && z->all ? 2 : could[i];
        }
        if (!z->all) {                          /* the one that reaches the furthest beyond is the wing or the fin: not a tailplane, not a pylon */
            float from = span[0].a, to = span[0].b, best = 0.0f;
            u32 first = 0;
            for (i = 1; i <= spans; i++) {
                float wide = -1.0f, level = 0.0f, reach = 0.0f, area = 0.0f;
                int grew = 1;
                if (i < spans && span[i].a <= to + 0.12f) { to = fmaxf(to, span[i].b); continue; }
                for (k = first; k < i; k++) if (could[span[k].which] && span[k].b - span[k].a > wide) { wide = span[k].b - span[k].a; level = span[k].v; }
                memset(wet, 0, sizeof wet);
                memcpy(tried, could, w->nbits);
                for (k = first; k < i; k++) if (could[span[k].which] && fabsf(span[k].v - level) < 0.8f * w->grown) {
                    const u32 it = span[k].which;
                    u32 j;
                    tried[it] = 2;
                    for (j = 0; j < 3u; j++) if (beyond[it][j] > -band) wet[weld[w->bits[it].tri][j]] = 1;
                }
                while (grew) {
                    u32 j;
                    grew = 0;
                    for (j = 0; j < w->nbits; j++) {
                        const u32 *q = weld[w->bits[j].tri];
                        if (tried[j] != 1) continue;
                        for (k = 0; k < 3u; k++) if (beyond[j][k] > -band && wet[q[k]]) break;
                        if (k == 3u) continue;
                        tried[j] = 2;
                        grew = 1;
                        for (k = 0; k < 3u; k++) if (beyond[j][k] > -band) wet[q[k]] = 1;
                    }
                }
                for (k = 0; k < w->nbits; k++) if (tried[k] == 2) {
                    reach = fmaxf(reach, fmaxf(beyond[k][0], fmaxf(beyond[k][1], beyond[k][2])));
                    area += area_of(m->c[w->bits[k].tri]);
                }
                if (wide > 0.0f && reach * sqrtf(area) > best) { best = reach * sqrtf(area); memcpy(state, tried, w->nbits); }
                if (i < spans) from = span[i].a, to = span[i].b, first = i;
            }
            (void)from;
        }
        for (round_ = 0; round_ < 2u; round_++) {                   /* what hangs on it goes with it: pylons, tanks, missiles */
            vec lo = v3(1e9f, 1e9f, 1e9f), hi = v3(-1e9f, -1e9f, -1e9f);
            for (i = 0; i < w->nbits; i++) if (state[i] == 2) for (k = 0; k < 3u; k++) {
                vec p = m->c[w->bits[i].tri][k].at;
                if (beyond[i][k] < 0.0f) continue;
                lo = v3(fminf(lo.x, p.x), fminf(lo.y, p.y), fminf(lo.z, p.z));
                hi = v3(fmaxf(hi.x, p.x), fmaxf(hi.y, p.y), fmaxf(hi.z, p.z));
            }
            for (i = 0; i < w->nbits; i++) if (state[i] == 1) {
                vec p = middle_of(m->c[w->bits[i].tri]);
                const float near = 0.25f;
                if (dot(z->n, p) - z->d > 0.0f && p.x > lo.x - near && p.x < hi.x + near && p.z > lo.z - near && p.z < hi.z + near
                    && p.y > lo.y - (round_ ? near : 2.5f) && p.y < hi.y + (round_ ? near : 2.5f)) state[i] = 2;
            }
        }
        /* the section */
        for (i = 0; i < w->nbits; i++) {
            const corner *q = m->c[w->bits[i].tri];
            const float *b = beyond[i];
            vec e[2];
            u32 n = 0;
            if (state[i] != 2) continue;
            in++;
            for (k = 0; k < 3u && n < 2u; k++) {
                const u32 j = (k + 1u) % 3u;
                if ((b[k] > 0.0f) == (b[j] > 0.0f)) continue;
                e[n++] = add(q[k].at, mul(sub(q[j].at, q[k].at), b[k] / (b[k] - b[j])));
            }
            if (n < 2u || seams >= SEAMS) continue;
            seam[seams].a = e[0]; seam[seams].b = e[1]; seam[seams++].tri = w->bits[i].tri;
        }
        if (!in || !seams) continue;
        for (i = 0; i < seams; i++) {
            float a = dot(z->u, seam[i].a), b = dot(z->u, seam[i].b), n = size_of(sub(seam[i].a, seam[i].b));
            u0 = fminf(u0, fminf(a, b));
            u1 = fmaxf(u1, fmaxf(a, b));
            v0 += 0.5f * n * (dot(z->v, seam[i].a) + dot(z->v, seam[i].b));
            all += n;
        }
        z->mid = all > 0.0f ? v0 / all : 0.0f;
        for (k = 0; k < BINS; k++) { low[k] = 1e9f; high[k] = -1e9f; }
        for (i = 0; i < seams; i++) for (k = 0; k <= 12u; k++) {
            vec p = add(seam[i].a, mul(sub(seam[i].b, seam[i].a), k / 12.0f));
            float v = dot(z->v, p);
            u32 b = (u32)held((dot(z->u, p) - u0) / fmaxf(u1 - u0, 1e-3f) * (BINS - 1) + 0.5f, 0.0f, BINS - 1.0f);
            low[b] = fminf(low[b], v);
            high[b] = fmaxf(high[b], v);
        }
        for (k = 0; k < BINS; k++) if (low[k] > high[k]) {
            u32 a = k, b = k;
            while (a && low[a] > high[a]) a--;
            while (b + 1u < BINS && low[b] > high[b]) b++;
            if (low[a] > high[a]) a = b;
            if (low[b] > high[b]) b = a;
            if (low[a] > high[a]) { low[k] = high[k] = z->mid; continue; }
            low[k] = b > a ? mixf(low[a], low[b], (float)(k - a) / (b - a)) : low[a];
            high[k] = b > a ? mixf(high[a], high[b], (float)(k - a) / (b - a)) : high[a];
        }
        /* places on the edge, evenly along it */
        for (i = 0; i < RIMS && all > 0.0f; i++) {
            float at = all * (i + rnd(&w->seed)) / RIMS, sum = 0.0f;
            for (k = 0; k + 1u < seams; k++) {
                float n = size_of(sub(seam[k].a, seam[k].b));
                if (sum + n > at) { at = (at - sum) / fmaxf(n, 1e-6f); break; }
                sum += n;
            }
            if (k + 1u == seams) at = rnd(&w->seed);
            z->rim[z->rims].at = add(seam[k].a, mul(sub(seam[k].b, seam[k].a), at));
            z->rim[z->rims].tri = seam[k].tri;
            {   const corner *q = m->c[seam[k].tri];
                z->rim[z->rims++].skin = unit(add(add(q[0].n, q[1].n), q[2].n));
            }
        }
        z->to = (u8)w->npieces++;
        z->ok = 1;
        for (i = 0; i < was; i++) {
            bit *q = &w->bits[i];
            const float least = fminf(beyond[i][0], fminf(beyond[i][1], beyond[i][2]));
            if (state[i] != 2) continue;
            if (least > band) { q->piece = z->to; continue; }
            if (w->nbits < BITS) {
                bit both = *q;
                both.piece = z->to;
                both.cuts[both.cuts[0] ? 1 : 0] = (u8)(1u + 2u * c + 1u);
                w->bits[w->nbits++] = both;
            }
            q->cuts[q->cuts[0] ? 1 : 0] = (u8)(1u + 2u * c);
        }
        dress(w, c, 1.0f, z->from, low, high, u0, u1);
        dress(w, c, -1.0f, z->to, low, high, u0, u1);
    }
    /* where the middle of each is */
    for (i = 0; i < w->npieces; i++) {
        piece *p = &w->pieces[i];
        vec sum = v3(0, 0, 0), n = v3(0, 0, 0);
        float all = 0.0f, round_ = 0.0f;
        for (k = 0; k < w->nbits; k++) {
            const corner *q = m->c[w->bits[k].tri];
            float a = area_of(q) * (w->bits[k].cuts[0] ? 0.5f : 1.0f);
            vec f;
            if (w->bits[k].piece != i) continue;
            sum = more(sum, middle_of(q), a);
            all += a;
            f = cross(sub(q[1].at, q[0].at), sub(q[2].at, q[0].at));
            n = add(n, v3(fabsf(f.x), fabsf(f.y), fabsf(f.z)));
        }
        if (!(all > 0.0f)) all = 1.0f;
        p->middle = i ? mul(sum, 1.0f / all) : v3(0, 0, 0);     /* the body turns around the game's own middle */
        p->flat = n.y >= n.x && n.y >= n.z ? v3(0, 1, 0) : n.x >= n.z ? v3(1, 0, 0) : v3(0, 0, 1);
        for (k = 0; k < w->nbits; k++) if (w->bits[k].piece == i && !w->bits[k].cuts[0])
            round_ = fmaxf(round_, size_of(sub(middle_of(m->c[w->bits[k].tri]), p->middle)));
        p->round = fmaxf(round_, 0.5f);
        p->used = 1;
    }
    for (c = 0; c < w->ncuts; c++) if (w->cuts[c].ok) {
        w->pieces[w->cuts[c].to].from = w->cuts[c].from;
        w->pieces[w->cuts[c].to].born = w->cuts[c].open;
    }
    share_edges(w);
}

static void pierce(wreck *w) {
    u32 *s = &w->seed, i, tries;
    w->nholes = 0;
    for (tries = 0; tries < 160u && w->nholes < PS2_WRECK_HOLES && w->m.tris; tries++) {
        const u32 t = (u32)(rnd(s) * 0.9999f * (float)w->m.tris);
        const corner *q = w->m.c[t];
        float a = sqrtf(rnd(s)), b = rnd(s), r;
        vec p, n = unit(add(add(q[0].n, q[1].n), q[2].n));
        if (area_of(q) < rnd(s) * 1.6f * w->grown) continue;
        p = add(add(mul(q[0].at, 1.0f - a), mul(q[1].at, a * (1.0f - b))), mul(q[2].at, a * b));
        r = (w->nholes < 5u ? from_to(s, 0.20f, 0.48f) : from_to(s, 0.06f, 0.15f)) * w->grown;
        if (fabsf(p.x) < 0.25f * w->body && p.z > w->m.high.z - 0.2f * w->length) continue;
        for (i = 0; i < w->nholes; i++) if (size_of(sub(w->holes[i].at, p)) < 1.3f * (w->holes[i].r + r)) break;
        if (i < w->nholes) continue;
        w->holes[w->nholes].at = p;
        w->holes[w->nholes].n = n;
        w->holes[w->nholes++].r = r;
    }
}

/* ---- things that fly around ---- */

static double *world_at(const wreck *w, const piece *p, vec m, double out[3]) {     /* from its home */
    vec o = out_of(&p->turn, sub(m, p->middle));
    out[0] = p->at[0] + o.x;
    out[1] = p->at[1] + o.y;
    out[2] = p->at[2] + o.z;
    (void)w;
    return out;
}
static vec speed_at(const piece *p, vec m) { return add(p->speed, cross(p->spin, out_of(&p->turn, sub(m, p->middle)))); }

static puff *puff_at(const double at[3], vec speed, float r, float life, float cool, u32 *s) {
    puff *p;
    u32 i = 0;
    do p = &puffs[next_puff++ % PUFFS]; while (p->used && ++i < 256u);      /* the next place that is free, or else that of an old one */
    memcpy(p->at, at, sizeof p->at);
    p->speed = speed;
    p->along = p->aside = v3(0, 0, 0);
    p->age = 0.0f;
    p->life = life;
    p->r0 = r;
    p->grow = 1.0f;
    p->widen = 0.85f;
    p->cool = cool;
    p->tongue = 0.0f;
    p->out = v3(0, 0, 0);
    p->quick = 0.45f;
    p->solid = 1.0f;
    p->slow = from_to(s, 2.6f, 4.4f);
    p->lift = from_to(s, 0.5f, 2.4f);
    p->seed = (u32)(rnd(s) * 16777215.0f);
    p->used = 1;
    p->whose = 0;
    p->earth = 0.0f;
    p->trail = p->burst = p->brief = p->late = 0;
    p->made = SOOT;
    p->lit = 0;
    return p;
}

static puff *new_puff(const wreck *w, const double at[3], vec speed, float r, float life, float cool, u32 *s) {
    const double here[3] = { w->home[0] + at[0], w->home[1] + at[1], w->home[2] + at[2] };
    puff *p = puff_at(here, speed, r, life, cool, s);
    p->whose = w->order;
    return p;
}

static void new_spark(const wreck *w, const double at[3], vec speed, float life, float r, float slow) {
    spark *p = &sparks[next_spark++ % SPARKS];
    int k;
    for (k = 0; k < 3; k++) p->at[k] = w->home[k] + at[k];
    p->speed = speed;
    p->age = 0.0f;
    p->life = life;
    p->r = r;
    p->slow = slow;
    p->used = 1;
}

static void new_drop(const double at[3], vec speed, float life, float r, float slow, u32 seed) {
    drop *p = &drops[next_drop++ % DROPS];
    memcpy(p->at, at, sizeof p->at);
    p->speed = speed;
    p->age = 0.0f;
    p->life = life;
    p->r = r;
    p->slow = slow;
    p->seed = seed;
    p->used = 1;
    p->ran = 0;
}

/* A sheet of skin with its paint, or a piece of a rib. */
static void new_shard(wreck *w, const piece *p, u32 tri, vec at, float push, float size) {
    u32 *s = &w->seed, i, k;
    const corner *q = w->m.c[tri];
    vec n = unit(add(add(q[0].n, q[1].n), q[2].n)), a = unit(more(sub(q[1].at, q[0].at), n, -dot(sub(q[1].at, q[0].at), n))), b = cross(n, a);
    shard *o = NULL;
    double here[3];
    for (i = 0; i < SHARDS && !o; i++) if (!w->shards[i].used) o = &w->shards[i];
    if (!o) return;
    memset(o, 0, sizeof *o);
    world_at(w, p, at, here);
    memcpy(o->at, here, sizeof here);
    o->speed = add(add(speed_at(p, at), mul(out_of(&p->turn, n), push * from_to(s, 0.2f, 1.0f))), mul(any_way(s), push * from_to(s, 0.2f, 0.8f)));
    o->axis = any_way(s);
    o->spin = from_to(s, 4.0f, 21.0f) / powf(w->grown, 0.5f);
    o->slow = from_to(s, 0.9f, 1.9f);
    o->turn = p->turn;
    o->n = n;
    o->paint = w->m.paint[tri];
    o->seed = (u8)(rnd(s) * 63.0f);
    o->used = 1;
    if (rnd(s) < 0.2f) {                            /* a rib */
        float far = size * from_to(s, 0.8f, 2.2f), thick = 0.05f * w->grown;
        vec way = unit(add(a, mul(b, from_to(s, -1.0f, 1.0f)))), side = cross(n, way);
        o->kind = PS2_WRECK_METAL;
        o->corners = 4;
        o->c[0] = add(mul(way, -far), mul(side, -thick)); o->c[1] = add(mul(way, far), mul(side, -thick));
        o->c[2] = add(mul(way, far * 0.92f), mul(side, thick)); o->c[3] = add(mul(way, -far * 0.95f), mul(side, thick));
        o->round = far;
        return;
    }
    o->kind = PS2_WRECK_SHARD;
    o->corners = (u8)(4u + (u32)(rnd(s) * 2.99f));
    {   vec e = sub(q[1].at, q[0].at), f = sub(q[2].at, q[0].at);
        float ee = dot(e, e), ef = dot(e, f), ff = dot(f, f), det = ee * ff - ef * ef, turn = rnd(s) * 6.28f, shape = from_to(s, 0.45f, 1.0f);
        if (fabsf(det) < 1e-9f) det = 1e-9f;
        for (k = 0; k < o->corners; k++) {
            float g = turn + (k + from_to(s, -0.3f, 0.3f)) * 2.0f * PI / o->corners, r = size * from_to(s, 0.55f, 1.0f);
            vec c = add(mul(a, r * cosf(g)), mul(b, r * shape * sinf(g))), h = add(sub(at, q[0].at), c);
            float x = dot(h, e), y = dot(h, f), i1 = (ff * x - ef * y) / det, i2 = (ee * y - ef * x) / det;
            o->st[k][0] = q[0].s + i1 * (q[1].s - q[0].s) + i2 * (q[2].s - q[0].s);
            o->st[k][1] = q[0].t + i1 * (q[1].t - q[0].t) + i2 * (q[2].t - q[0].t);
            o->c[k] = more(c, n, from_to(s, -0.12f, 0.12f) * size);
            o->round = fmaxf(o->round, size_of(o->c[k]));
        }
    }
}

static void new_strand(u32 no, u8 piece_, vec root, float flow, float r, float far, u32 *s) {
    strand *t;
    u32 i;
    for (i = 0; i < STRANDS && strands[next_strand % STRANDS].used; i++) next_strand++;     /* if none is free the next one gives way */
    t = &strands[next_strand++ % STRANDS];
    memset(t, 0, sizeof *t);
    t->wreck = (u16)no;
    t->piece = piece_;
    t->root = root;
    t->aside = mul(unit(v3(root.x + from_to(s, -1.5f, 1.5f), root.y + from_to(s, -1.5f, 1.5f), 0.0f)), far * from_to(s, 0.03f, 0.25f));
    t->flow = flow;
    t->r = r;
    t->far = far;
    t->turn = from_to(s, 0.0f, 0.08f);
    t->used = 1;
}

/* It runs from a place in a bunch: a few broad strands, more that are thin, and some like a hair.  wide: along the edge, how far apart
   they begin. */
static void new_bunch(u32 no, u8 piece_, vec root, vec wide, float flow, u32 many, float g, u32 *s) {
    u32 i;
    for (i = 0; i < many; i++) {
        const float kind = rnd(s), r = kind < 0.20f ? from_to(s, 0.045f, 0.085f) : kind < 0.70f ? from_to(s, 0.020f, 0.042f) : from_to(s, 0.008f, 0.016f);
        new_strand(no, piece_, more(root, wide, from_to(s, -1.0f, 1.0f)), flow * from_to(s, 0.35f, 1.0f), r * sqrtf(g), (kind < 0.20f ? from_to(s, 13.0f, 28.0f) : from_to(s, 7.0f, 22.0f)) * sqrtf(g), s);
    }
}

/* Where the air leaves the aircraft so far out from its middle: the rearmost place of all that is there, and the piece that has it. */
static int rear_of(const wreck *w, float x, vec *at, u8 *piece_) {
    float rear = 1e9f;
    u32 i, k;
    for (i = 0; i < w->nbits; i++) for (k = 0; k < 3u && !w->bits[i].cuts[0]; k++) {
        const corner *q = w->m.c[w->bits[i].tri];
        const vec a = q[k].at, b = q[(k + 1u) % 3u].at;
        vec p;
        if ((a.x > x) == (b.x > x)) continue;
        p = add(a, mul(sub(b, a), (x - a.x) / (b.x - a.x)));
        if (p.z >= rear) continue;
        rear = p.z;
        *at = p;
        *piece_ = w->bits[i].piece;
    }
    return rear < 1e9f;
}

/* Any direction; up: only such as lead away from a surface that faces there. */
static vec way_out(const vec *up, u32 *s) {
    const vec way = any_way(s);
    return up ? unit(more(way, *up, fmaxf(-2.0f * dot(way, *up), 0.0f) + 0.15f)) : way;
}

/* Its fuel burns: a few great lumps that are white in their middle, soot between them, smaller ones around that cool
   sooner, with tongues at first, and some that fly on with the wreck.  Burning fragments fly out of it, and embers.
   up: it lies on a surface that faces there, and rises from it. */
static void fireball(wreck *w, const double at[3], vec v, float much, const vec *up) {
    static const struct { u32 many; float out[2], r[2], cool[2], life[2], slow[2], tongue; } ring[5] = {
        { 4, { 5.0f, 9.0f }, { 7.5f, 9.5f }, { 1.05f, 1.30f }, { 2.6f, 3.4f }, { 2.2f, 2.6f }, 0.0f },
        { 5, { 7.0f, 12.0f }, { 5.0f, 7.5f }, { 0.35f, 0.50f }, { 2.2f, 3.0f }, { 2.2f, 2.8f }, 0.0f },
        { 9, { 10.0f, 15.0f }, { 4.0f, 6.2f }, { 0.80f, 1.10f }, { 2.2f, 3.0f }, { 2.1f, 2.8f }, 0.8f },
        { 10, { 14.0f, 18.0f }, { 2.4f, 4.0f }, { 0.50f, 0.80f }, { 1.6f, 2.4f }, { 2.1f, 3.0f }, 2.2f },
        { 5, { 0.5f, 4.0f }, { 1.6f, 2.8f }, { 0.50f, 0.85f }, { 1.4f, 2.2f }, { 0.9f, 1.9f }, 0.0f },
    };
    u32 *s = &w->seed, k, i;
    const float size = w->grown * much;
    int j;
    {   flash *f = &flashes[next_flash++ % FLASHES];
        for (j = 0; j < 3; j++) f->at[j] = w->home[j] + at[j] + (up ? ((const float *)up)[j] * 7.0f * size : 0.0f);
        f->speed = v;
        f->up = up ? *up : v3(0, 0, 0);
        f->lies = up != NULL;
        f->slow = 2.4f;
        f->age = 0.0f;
        f->size = size;
        f->seed = w->seed;
        f->used = 1;
    }
    for (i = 0; i < (u32)(5.0f * much + 1.5f) && !up; i++) {
        brand *b = &brands[next_brand++ % BRANDS];
        for (j = 0; j < 3; j++) b->at[j] = w->home[j] + at[j];
        b->speed = more(mul(v, 0.7f), any_way(s), from_to(s, 36.0f, 70.0f) * sqrtf(size));
        b->slow = from_to(s, 1.0f, 1.8f);
        b->age = 0.0f;
        b->life = from_to(s, 1.1f, 2.2f);
        b->r = from_to(s, 0.16f, 0.34f) * sqrtf(size);
        b->seed = (u32)(rnd(s) * 16777215.0f);
        b->used = 1;
    }
    for (i = 0; i < (u32)(70.0f * much); i++)
        new_spark(w, at, more(v, way_out(up, s), from_to(s, 26.0f, 88.0f) * sqrtf(size)), from_to(s, 0.5f, 1.7f), from_to(s, 0.05f, 0.13f) * sqrtf(size), from_to(s, 1.2f, 2.6f));
    for (k = 0; k < 5u; k++) for (i = 0; i < ring[k].many; i++) {
        const vec way = way_out(up, s);
        const float r = from_to(s, ring[k].r[0], ring[k].r[1]) * size;
        puff *q = new_puff(w, at, v, 0.25f * r, from_to(s, ring[k].life[0], ring[k].life[1]), from_to(s, ring[k].cool[0], ring[k].cool[1]), s);
        q->burst = 1;
        q->out = mul(way, from_to(s, ring[k].out[0], ring[k].out[1]) * size);
        q->quick = from_to(s, 0.06f, 0.10f);
        q->grow = 0.5f * r;
        q->slow = from_to(s, ring[k].slow[0], ring[k].slow[1]);
        q->along = mul(v, k == 4u ? from_to(s, 0.025f, 0.045f) : from_to(s, 0.004f, 0.012f));      /* the air draws it out */
        if (ring[k].tongue > 0.0f) {
            q->aside = mul(way, 0.01f);
            q->tongue = r * ring[k].tongue * from_to(s, 0.5f, 1.0f);
        }
        if (up) {
            q->out = more(q->out, *up, 0.8f * r);
            q->speed = mul(*up, from_to(s, 8.0f, 14.0f));
            q->slow = 0.5f;
            q->lift = from_to(s, 2.0f, 4.0f);
            q->widen = 0.42f;
            q->life *= 2.3f;
            q->cool = fmaxf(1.65f * q->cool, from_to(s, 0.85f, 1.25f));
            q->late = 1;
        }
    }
}

/* The moment of a hit, or of a piece coming off.  fuel: all of it explodes. */
static void blast(wreck *w, const piece *p, vec m, float much, int fuel) {
    u32 *s = &w->seed, i, n;
    const float g = w->grown;
    double at[3], here[3];
    vec v = speed_at(p, m);
    int k;
    world_at(w, p, m, at);
    if (much > 0.5f) {
        for (k = 0; k < 3; k++) w->burst[k] = w->home[k] + at[k];
        w->mist = TICK;
        w->wet = 0;
    }
    n = (u32)(120.0f * much);
    for (i = 0; i < n; i++) {
        vec way = any_way(s);
        float fast = 14.0f + 105.0f * rnd(s) * rnd(s);
        for (k = 0; k < 3; k++) here[k] = at[k] + ((float *)&way)[k] * from_to(s, 0.2f, 1.6f) * g;
        new_spark(w, here, more(mul(v, 0.93f), way, fast * sqrtf(g)), from_to(s, 0.25f, 1.25f), from_to(s, 0.014f, 0.034f) * sqrtf(g), from_to(s, 0.9f, 2.4f));
    }
    n = (u32)((fuel ? 18.0f : 20.0f) * much);
    for (i = 0; i < n; i++) {                       /* oil and splinters, thrown out as spikes, far out of a ball of fire: a few long ones, many short and broad ones */
        jet *j = &jets[next_jet++ % JETS];
        const int long_ = i % 3u == 0u;
        const float large = fuel ? powf(g, 0.85f) * 3.0f : g;
        for (k = 0; k < 3; k++) j->at[k] = w->home[k] + at[k];
        j->speed = v;
        j->way = any_way(s);
        j->age = 0.0f;
        j->life = fuel ? from_to(s, 0.8f, 1.5f) : from_to(s, 0.6f, 1.1f);
        j->far = (long_ ? from_to(s, 9.0f, 15.0f) : from_to(s, 4.5f, 9.0f)) * large * (0.6f + 0.4f * much);
        j->r = (long_ ? from_to(s, 0.6f, 1.1f) : from_to(s, 0.8f, 1.5f)) * powf(g, 0.8f) * (fuel ? 3.2f : 1.0f) * (0.6f + 0.4f * much);
        j->seed = (u32)(rnd(s) * 1023.0f);
        j->made = SOOT;
        j->lit = 0;
        j->used = 1;
    }
    n = (u32)(130.0f * much);
    for (i = 0; i < n; i++) {
        vec way = any_way(s);
        const float large = rnd(s);
        for (k = 0; k < 3; k++) here[k] = w->home[k] + at[k] + ((float *)&way)[k] * g;
        new_drop(here, more(v, way, from_to(s, 6.0f, 46.0f) * sqrtf(g)), from_to(s, 0.6f, 1.9f), (0.025f + 0.10f * large * large * large) * sqrtf(g),
                 from_to(s, 0.9f, 2.2f), (u32)(rnd(s) * 65535.0f));
    }
    if (fuel) {
        fireball(w, at, mul(v, 0.93f), much, NULL);
        w->fire = w->age;
        return;
    }
    n = (u32)(20.0f * much + 0.5f);
    for (i = 0; i < n; i++) {                       /* fire that goes on with it, and what is left of that */
        const int core = i % 3u == 0u;              /* large and slow in the middle, smaller lumps all around that cool sooner */
        vec way = any_way(s);
        puff *q;
        for (k = 0; k < 3; k++) here[k] = at[k] + ((float *)&way)[k] * from_to(s, 0.2f, 1.3f) * g;
        q = new_puff(w, here, more(v, way, core ? from_to(s, 2.0f, 9.0f) * g : from_to(s, 5.0f, 15.0f) * powf(g, 0.7f)), (core ? from_to(s, 0.9f, 1.5f) : from_to(s, 0.3f, 0.8f)) * g,
                     from_to(s, 1.0f, 2.1f), core ? from_to(s, 0.6f, 0.9f) : from_to(s, 0.34f, 0.7f), s);
        q->grow = (core ? 1.2f : from_to(s, 0.5f, 0.9f)) * g;
        q->slow = core ? from_to(s, 2.0f, 2.4f) : from_to(s, 2.1f, 2.9f);       /* the aircraft leaves it behind: all of it, or it hangs there like beads on a string */
        q->along = mul(v, core ? from_to(s, 0.010f, 0.022f) : 0.008f);          /* and the air draws it out */
        if (!core) {                                /* tongues that lick outwards */
            q->aside = mul(way, 0.01f);
            q->tongue = q->r0 * from_to(s, 0.6f, 2.0f);
        }
    }
}

/* ---- where it comes down ---- */

/* A column of water or earth that shoots that far out of the surface: a row of lumps, the last ones small, that keep together
   while it rises.  Then it sinks back. */
static void column(const double at[3], vec way, float far, float thick, float soon, float life, int made, float earth, u32 *s) {
    const int many = (int)held(far / (1.5f * thick) + 2.5f, 3.0f, 10.0f);
    int i;
    way = unit(way);
    for (i = 0; i < many; i++) {
        const float f = ((float)i + 0.7f) / (float)many, r = thick * (1.0f - 0.74f * powf(f, 1.5f)) * from_to(s, 0.85f, 1.15f);
        puff *q = puff_at(at, v3(0, 0, 0), 0.30f * r, life * from_to(s, 0.9f, 1.1f), 0.0f, s);
        q->made = (u8)(made & 3);
        q->lit = (u8)(made >> 2);
        q->earth = earth;
        q->burst = 1;
        q->out = add(mul(way, far * f), mul(any_way(s), 0.22f * r));
        q->quick = soon;
        q->grow = 0.47f * r;
        q->widen = 0.45f;
        q->aside = mul(way, 0.95f * far / (float)many);
        q->solid = 1.0f - 0.35f * f;
        q->slow = 0.55f;
        q->lift = -8.5f;
    }
}

/* A cloud of spray or dust that goes that way and hangs in the air for a while. */
static void cloud(const double at[3], vec out, float r, float solid, float life, int made, float earth, u32 *s) {
    puff *q = puff_at(at, mul(out, 0.05f), 0.35f * r, life, 0.0f, s);
    q->made = (u8)(made & 3);
    q->lit = (u8)(made >> 2);
    q->earth = earth;
    q->burst = 1;
    q->out = out;
    q->quick = from_to(s, 0.35f, 0.65f);
    q->grow = 0.43f * r;
    q->widen = q->made == WATER ? 0.45f : 0.85f;
    q->solid = solid;
    q->slow = 0.4f;
    q->lift = from_to(s, 0.1f, 0.5f);
}

static void spike(const double at[3], vec way, float far, float r, float life, int made, float earth, u32 *s) {
    jet *j = &jets[next_jet++ % JETS];
    memcpy(j->at, at, sizeof j->at);
    j->speed = v3(0, 0, 0);
    j->way = unit(way);
    j->age = 0.0f;
    j->life = life;
    j->far = far;
    j->r = r;
    j->earth = earth;
    j->seed = (u32)(rnd(s) * 1023.0f);
    j->made = (u8)(made & 3);
    j->lit = (u8)(made >> 2);
    j->used = 1;
}

/* The axes of a surface: how something flew over it, across that, and up. */
typedef struct { vec ahead, side, up; float lean; } plane;      /* lean: 0 it came from above, 1 it came in flat and fast */
static vec leads(const plane *p, float round, float rise) {     /* a direction: around it, and that much up for one outwards */
    return unit(add(add(mul(p->ahead, cosf(round)), mul(p->side, sinf(round))), mul(p->up, rise)));
}

/* One tall spire a little further on, a crown of spikes, a broad foot, drops far to the sides, and spray that hangs in the air. */
static void water_up(const double at[3], const plane *p, float size, int body, int lit, u32 *s) {
    const float high = powf(size, 0.75f);
    const int made = WATER | lit;
    double on[3];
    u32 i, n;
    int k;
    for (k = 0; k < 3; k++) on[k] = at[k] + ((const float *)&p->ahead)[k] * 7.0f * p->lean * size;
    column(on, more(more(p->up, p->ahead, 0.10f * p->lean), any_way(s), 0.05f), high * (body ? from_to(s, 44.0f, 50.0f) : from_to(s, 26.0f, 32.0f)),
           high * (body ? 9.0f : 5.4f), 0.17f, from_to(s, 1.9f, 2.2f), made, 0.0f, s);
    for (i = 0; i < 3u; i++)
        column(on, more(more(p->up, p->side, ((float)i - 1.0f) * from_to(s, 0.12f, 0.24f)), any_way(s), 0.06f), high * (body ? from_to(s, 26.0f, 42.0f) : from_to(s, 14.0f, 24.0f)),
               high * (body ? 7.6f : 4.4f), 0.17f, from_to(s, 1.7f, 2.1f), made, 0.0f, s);
    n = body ? 7u : 3u;
    for (i = 0; i < n; i++)
        column(at, more(leads(p, 2.0f * PI * ((float)i + rnd(s)) / (float)n, from_to(s, 1.6f, 3.2f)), p->ahead, 0.25f * p->lean), high * from_to(s, 13.0f, 23.0f),
               high * from_to(s, 3.6f, 5.0f), 0.16f, from_to(s, 1.6f, 2.4f), made, 0.0f, s);
    n = body ? 22u : 9u;
    for (i = 0; i < n; i++)
        spike(at, more(leads(p, 2.0f * PI * ((float)i + rnd(s)) / (float)n, from_to(s, 0.3f, 1.5f)), p->ahead, 0.3f * p->lean), high * from_to(s, 20.0f, 40.0f),
              high * from_to(s, 1.5f, 2.8f), from_to(s, 0.9f, 1.5f), made, 0.0f, s);
    n = body ? 12u : 5u;
    for (i = 0; i < n; i++) {           /* sheets that burst into drops */
        const float round = 2.0f * PI * ((float)i + rnd(s)) / (float)n, rise = from_to(s, 0.2f, 0.9f), fast = from_to(s, 26.0f, 52.0f) * sqrtf(high);
        for (k = 0; k < 34; k++) {
            const float large = rnd(s);
            new_drop(at, mul(leads(p, round + from_to(s, -0.22f, 0.22f), rise * from_to(s, 0.6f, 1.4f)), fast * from_to(s, 0.6f, 1.15f)), from_to(s, 1.0f, 2.4f),
                     (0.06f + 0.20f * large * large * large) * sqrtf(high), from_to(s, 0.35f, 0.8f), (u32)(rnd(s) * 65535.0f) | MADE(WATER));
        }
    }
    n = body ? 13u : 5u;
    for (i = 0; i < n; i++)
        cloud(at, mul(leads(p, 2.0f * PI * ((float)i + rnd(s)) / (float)n, from_to(s, 0.15f, 0.7f)), high * from_to(s, 10.0f, 25.0f)), high * from_to(s, 7.0f, 13.0f),
              from_to(s, 0.07f, 0.17f), from_to(s, 3.2f, 5.6f), made, 0.0f, s);
}

/* Then the water closes over it, and what rises in the middle is a last heap. */
#define HEAP 1.7f               /* seconds after it has fallen in */
static void water_back(const site *o) {
    const plane p = { o->ahead, cross(o->way, o->ahead), o->way, 0.0f };
    const float high = powf(o->size, 0.75f);
    u32 seed = o->seed, *s = &seed, i;
    column(o->at, more(o->way, any_way(s), 0.08f), high * from_to(s, 21.0f, 25.0f), high * 9.0f, 0.40f, 2.9f, WATER, 0.0f, s);
    for (i = 0; i < 8u; i++)
        column(o->at, leads(&p, 2.0f * PI * ((float)i + rnd(s)) / 8.0f, from_to(s, 1.2f, 3.4f)), high * from_to(s, 10.0f, 18.0f), high * from_to(s, 3.6f, 5.6f),
               0.40f, from_to(s, 2.1f, 2.8f), WATER, 0.0f, s);
    for (i = 0; i < 6u; i++)
        cloud(o->at, mul(leads(&p, 2.0f * PI * ((float)i + rnd(s)) / 6.0f, 0.8f), high * from_to(s, 5.0f, 12.0f)), high * from_to(s, 6.0f, 10.0f),
              from_to(s, 0.07f, 0.15f), from_to(s, 3.0f, 4.6f), WATER, 0.0f, s);
}

/* Columns and spikes of earth, and a low skirt of dust that rolls outwards, most of it onwards. */
static void earth_up(const double at[3], const plane *p, float size, int body, int lit, float earth, u32 *s) {
    const float high = powf(size, 0.75f);
    const int made = EARTH | lit;
    u32 i, n;
    n = body ? 8u : 3u;
    for (i = 0; i < n; i++)
        column(at, more(leads(p, 2.0f * PI * ((float)i + rnd(s)) / (float)n, from_to(s, 0.7f, 3.0f)), p->ahead, 0.4f * p->lean), high * from_to(s, 13.0f, 27.0f),
               high * from_to(s, 2.6f, 4.4f), 0.16f, from_to(s, 1.5f, 2.4f), made, earth, s);
    n = body ? 16u : 7u;
    for (i = 0; i < n; i++)
        spike(at, more(leads(p, 2.0f * PI * ((float)i + rnd(s)) / (float)n, from_to(s, 0.3f, 2.2f)), p->ahead, 0.4f * p->lean), high * from_to(s, 17.0f, 32.0f),
              high * from_to(s, 1.6f, 2.8f), from_to(s, 1.0f, 1.7f), made, earth, s);
    n = body ? 26u : 6u;
    for (i = 0; i < n; i++)
        cloud(at, more(mul(leads(p, 2.0f * PI * ((float)i + rnd(s)) / (float)n, from_to(s, 0.05f, 0.35f)), high * from_to(s, 12.0f, 38.0f)), p->ahead, high * p->lean * from_to(s, 0.0f, 24.0f)),
              high * from_to(s, 5.5f, 10.0f), from_to(s, 0.45f, 0.70f), from_to(s, 4.0f, 7.5f), made, earth, s);
}

/* A colour in one number that a float holds exactly. */
static float packed(const float c[3]) {
    const float grey = (c[0] + c[1] + c[2]) / 3.0f;
    u32 n = 0;
    int k;
    for (k = 2; k >= 0; k--) n = n << 8 | (u32)(255.0f * held(mixf(c[k], grey, 0.12f), 0.0f, 1.0f));      /* dust is a little greyer than the ground */
    return (float)n;
}

/* A piece reaches the surface.  was: where it was a step ago, from the wreck's home; NULL: the aircraft has flown into it. */
static void comes_down(wreck *w, piece *p, int body, const double was[3]) {
    u32 *s = &w->seed, i;
    ps2_land_spot on;
    plane q;
    double at[3];
    vec v = p->speed;
    float fast = size_of(v), size, earth;
    int k;
    {   double part = was ? 1.0 : 0.0;
        for (i = 0; i < 3u; i++) {      /* just there, also on a slope */
            for (k = 0; k < 3; k++)
                at[k] = w->home[k] + (was ? was[k] + (p->at[k] - was[k]) * part : p->at[k] + ((const float *)&v)[k] * part);
            below(at[0], at[1], &on);
            if (was) part = fmin(fmax(part + (at[2] - on.high) / fmax(was[2] - p->at[2], 1e-3), 0.0), 1.0);
            else part = fmin(fmax(part + (at[2] - on.high) / fmaxf(-v.z, 20.0f), 0.0), 0.15);
        }
        at[2] = on.high;
    }
    if (fast > 400.0f) v = mul(v, 400.0f / fast), fast = 400.0f;
    q.up = v3(on.way[0], on.way[1], on.way[2]);
    q.ahead = more(v, q.up, -dot(v, q.up));
    q.lean = held(size_of(q.ahead) / 250.0f, 0.0f, 1.0f);
    q.ahead = size_of(q.ahead) > 1.0f ? unit(q.ahead) : unit(cross(q.up, v3(0.3f, 1.0f, 0.0f)));
    q.side = cross(q.up, q.ahead);
    size = held(w->grown * (body ? 1.0f : held(p->round / (0.42f * w->length), 0.2f, 0.65f)), 0.15f, 3.0f);
    earth = packed(on.colour);

    if (on.water) water_up(at, &q, size, body, body ? LIT : 0, s);
    else earth_up(at, &q, size, body, body ? LIT : 0, earth, s);
    if (body) {                         /* what is left of its fuel: less if it has only just exploded */
        const float left = w->crash || w->age - w->fire > 1.0f ? 1.0f : 0.75f;
        const double from[3] = { at[0] - w->home[0], at[1] - w->home[1], at[2] - w->home[2] };
        fireball(w, from, v3(0, 0, 0), left * (on.water ? 1.05f : 1.15f) * size / w->grown, &q.up);
        for (i = 0; i < 150u; i++)      /* sparks that fly out before its fire */
            new_spark(w, from, mul(way_out(&q.up, s), from_to(s, 170.0f, 420.0f) * sqrtf(size)), from_to(s, 0.3f, 1.1f), from_to(s, 0.06f, 0.18f) * sqrtf(size), from_to(s, 5.0f, 7.0f));
        w->fire = w->age;
    }
    if (body && w->nbits) {             /* and sheets of its skin */
        const vec kept = p->speed;
        p->speed = more(mul(q.up, 34.0f), q.ahead, 60.0f * q.lean);
        for (i = 0; i < 18u; i++) {
            const bit *b = &w->bits[(u32)(rnd(s) * 0.9999f * (float)w->nbits)];
            const float small = rnd(s);
            new_shard(w, p, b->tri, middle_of(w->m.c[b->tri]), 26.0f, sqrtf(w->grown) * (0.35f + 1.1f * small * small));
        }
        p->speed = kept;
    }
    {   site *o = &sites[0];
        for (i = 1; i < SITES; i++) if (!sites[i].used ? o->used : o->used && sites[i].age / sites[i].life > o->age / o->life) o = &sites[i];
        memset(o, 0, sizeof *o);
        memcpy(o->at, at, sizeof o->at);
        o->way = q.up;
        o->ahead = q.ahead;
        o->size = size;
        o->water = (u8)(on.water != 0);
        o->body = (u8)body;
        o->life = on.water ? (body ? 8.5f : 6.5f) : body ? 30.0f : 17.0f;
        o->seed = (u32)(rnd(s) * 16777215.0f);
        o->used = 1;
    }
    if (body && !(w->mine && (w->crash || !on.water))) {        /* the game has sounds for a player's own, but none if it falls into the sea */
        thud *t = &thuds[next_thud++ % THUDS];
        memcpy(t->at, at, sizeof t->at);
        t->age = 0.0f;
        t->size = size;
        t->water = (u8)(on.water != 0);
        t->used = 1;
    }
    if (body) w->follow = 0;
    w->over = fmaxf(w->over, w->age + 6.0f);
    p->down = TICK;
    p->speed = mul(p->speed, 0.35f);    /* what is left of it goes on for a moment, out of sight */
    p->spin = mul(p->spin, 0.4f);
    if (!was) p->gone = 1;
}

/* How strongly it still burns there. */
#define SMOKE_LEFT 10.0f        /* seconds: the last of its smoke needs so long to go */
static float site_burns(const site *o) { return o->water ? 0.0f : held((o->life - SMOKE_LEFT - o->age) / 5.0f, 0.0f, 1.0f); }

static void tick_sites(void) {
    u32 i;
    for (i = 0; i < THUDS; i++) thuds[i].age += TICK;
    for (i = 0; i < SITES; i++) {
        site *o = &sites[i];
        const float left = site_burns(o), wide = powf(o->size, 0.7f);
        u32 *s = &o->seed;
        if (!o->used) continue;
        o->age += TICK;
        if (o->age >= o->life) { o->used = 0; continue; }
        if (o->water && o->body && o->age >= HEAP && o->age - TICK < HEAP) water_back(o);
        if (left <= 0.0f) continue;
        if (o->steps % (o->body ? 2u : 4u) == 0u) {     /* the fire: lumps that boil up, go out and turn into its smoke */
            const float round = 2.0f * PI * rnd(s), far = (o->body ? 5.0f : 1.6f) * wide * sqrtf(rnd(s)) * mixf(0.4f, 1.0f, left), r = (o->body ? from_to(s, 0.9f, 1.7f) : from_to(s, 0.6f, 1.0f)) * wide * mixf(0.5f, 1.0f, left);
            const vec off = add(add(mul(o->ahead, far * cosf(round)), mul(cross(o->way, o->ahead), far * sinf(round))), mul(o->way, 0.7f * r));
            double at[3];
            puff *q;
            int k;
            for (k = 0; k < 3; k++) at[k] = o->at[k] + ((const float *)&off)[k];
            q = puff_at(at, v3(from_to(s, 0.3f, 1.6f), from_to(s, -0.4f, 0.9f), from_to(s, 3.0f, 7.0f) * sqrtf(wide)), 0.45f * r, from_to(s, 1.0f, 1.6f), from_to(s, 0.40f, 0.70f), s);
            q->burst = 1;
            q->quick = 0.25f;
            q->grow = 0.45f * r;
            q->slow = 0.3f;
            q->lift = 5.0f;
            q->aside = v3(0.004f, 0.002f, 0.01f);
            q->tongue = r * from_to(s, 0.5f, 1.8f);
        }
        if (o->steps++ % 4u) continue;
        {   double at[3];
            const vec off = mul(add(mul(o->ahead, from_to(s, -1.0f, 1.0f)), mul(cross(o->way, o->ahead), from_to(s, -1.0f, 1.0f))), 2.2f * wide);
            puff *q;
            int k;
            for (k = 0; k < 3; k++) at[k] = o->at[k] + ((const float *)&off)[k] + ((const float *)&o->way)[k] * 1.5f * wide;
            q = puff_at(at, v3(from_to(s, 1.6f, 3.2f), from_to(s, 0.4f, 1.6f), from_to(s, 7.0f, 10.0f) * sqrtf(wide)), from_to(s, 0.9f, 1.5f) * wide * mixf(0.5f, 1.0f, left),
                        from_to(s, 6.0f, SMOKE_LEFT - 0.3f), from_to(s, 0.05f, 0.12f), s);
            q->grow = from_to(s, 1.9f, 2.6f) * wide * mixf(0.5f, 1.0f, left);
            q->solid = 0.55f * mixf(0.4f, 1.0f, left);
            q->slow = 0.16f;
            q->lift = 0.8f;
        }
    }
}

static u32 root_of(const wreck *w, u32 p) {     /* pieces that are still part of another */
    u32 n = 0;
    while (p && !w->pieces[p].free && n++ < PS2_WRECK_PIECES) p = w->pieces[p].from;
    return p;
}

/* The piece that has this place of an edge, or the next one along it that is still there.  NULL: none. */
static const piece *holder(const wreck *w, const cut *c, u32 *r, int stump) {
    u32 i;
    for (i = 0; i < c->rims; i++, *r = (*r + 1u) % c->rims) if (c->rim[*r].on[stump] != NOBODY) {
        const piece *p = &w->pieces[root_of(w, c->rim[*r].on[stump])];
        return p->gone ? NULL : p;
    }
    return NULL;
}

static int on_body(const wreck *w, const cut *c, u32 r) { return c->rim[r].on[1] != NOBODY && !root_of(w, c->rim[r].on[1]); }

/* The great fire stays with the body, or that would fall without smoke: what comes off later may take most of its tear along.
   Then it burns where most of the body is torn. */
static void great_fire(wreck *w) {
    u32 i, k, n, most = 0, best = 0;
    for (i = 0; i < w->ncuts; i++) {
        const cut *c = &w->cuts[i];
        for (n = k = 0; c->done && k < c->rims; k++) n += (u32)on_body(w, c, k) * (c->fire == 1.0f ? 4u : 1u);
        if (n >= most) most = n, best = i;          /* of two alike the later one: that has taken the other's place */
    }
    for (i = 0; most && i < w->ncuts; i++) w->cuts[i].fire = i == best ? 1.0f : fminf(w->cuts[i].fire, 0.6f);
}

/* Sheets of skin from around a tear. */
static void scatter(wreck *w, const cut *c, const piece *p, u32 many, float push) {
    u32 *s = &w->seed, i;
    for (i = 0; i < many && c->rims; i++) {
        const u32 r = (u32)(rnd(s) * 0.9999f * (float)c->rims);
        vec e = unit(more(c->n, c->rim[r].skin, -dot(c->n, c->rim[r].skin)));
        float small = rnd(s);
        new_shard(w, p, c->rim[r].tri, more(c->rim[r].at, e, from_to(s, -1.4f, 1.4f) * c->size), push, c->size * (0.12f + 0.62f * small * small));
    }
}

/* A piece comes off. */
static void open_cut(wreck *w, u32 no) {
    cut *c = &w->cuts[no];
    piece *from = &w->pieces[c->from], *to = &w->pieces[c->to];
    u32 *s = &w->seed, i, index = (u32)(w - wrecks);
    vec mid = v3(0, 0, 0), push, out;
    const float g = w->grown;
    int heavy = c->all;
    c->done = 1;
    for (i = 0; i < c->rims; i++) mid = add(mid, c->rim[i].at);
    if (c->rims) mid = mul(mid, 1.0f / c->rims);
    world_at(w, from, to->middle, to->at);
    to->speed = speed_at(from, to->middle);
    to->turn = from->turn;
    to->free = 1;
    out = out_of(&from->turn, c->n);
    push = add(mul(out, from_to(s, 5.0f, 13.0f)), v3(from_to(s, -4.0f, 4.0f), from_to(s, -4.0f, 4.0f), from_to(s, 1.0f, 9.0f)));
    to->speed = add(to->speed, mul(push, heavy ? 0.45f : 1.0f));
    {   /* a wing turns over around its length and wheels; what is long and heavy does it slowly */
        vec span = out, across = out_of(&from->turn, to->flat);
        float fast = from_to(s, 3.2f, 7.5f) / powf(g, 1.1f) * (rnd(s) < 0.5f ? -1.0f : 1.0f);
        to->spin = add(from->spin, add(mul(span, heavy ? 0.3f * fast : fast), mul(across, from_to(s, -2.4f, 2.4f) / g)));
        to->spin = add(to->spin, mul(any_way(s), 0.8f / g));
    }
    to->slow = heavy ? from_to(s, 0.42f, 0.55f) : from_to(s, 0.52f, 0.78f);
    to->fall = heavy ? 0.8f : from_to(s, 0.6f, 0.85f);
    to->soot = from->soot * from_to(s, 0.3f, 0.75f);
    scatter(w, c, from, no ? 14u : 26u, 14.0f + 9.0f * g);
    if (no) blast(w, from, mid, heavy ? 0.6f : 0.35f, 0);
    s = &w->oil;
    for (i = 0; i < 6u && c->rims; i++) {           /* oil, at a few places on both sides of the tear */
        const int stump = i < 4u;
        u32 r = (u32)(rnd(s) * 0.9999f * (float)c->rims);
        if (!holder(w, c, &r, stump)) continue;
        new_bunch(index, c->rim[r].on[stump], edge_of(c, r, stump, 0.1f), mul(c->v, 0.35f * c->size), c->leak * (stump ? from_to(s, 0.9f, 2.0f) : from_to(s, 0.4f, 1.0f)),
                  2u + (u32)(rnd(s) * 3.0f), g * (stump ? 1.0f : 0.6f), s);
    }
    great_fire(w);
}

/* ---- one is shot down ---- */

static void choose_mesh(wreck *w, const known_craft *k) {
    memcpy(&w->m, &k->m, sizeof w->m);
    memcpy(w->own, k->own, sizeof w->own);
    w->owns = k->owns;
    sheets(&w->m, w->m.tris);
}

static void build(wreck *w) {
    u32 i, *s = &w->oil;
    vec hit = v3(0, 0, 0);
    measure(w);
    plan(w);
    carve(w);
    pierce(w);
    w->waiting = 0;
    if (w->ncuts && w->cuts[0].ok) {
        const cut *c = &w->cuts[0];
        for (i = 0; i < c->rims; i++) hit = add(hit, c->rim[i].at);
        if (c->rims) hit = mul(hit, 1.0f / c->rims);
        hit.x *= 0.6f;
        /* it rolls to the side that has lost its wing */
        {   float side = c->n.x > 0.0f ? 1.0f : -1.0f;
            w->pieces[0].flat = v3(from_to(&w->seed, -0.5f, 0.5f), from_to(&w->seed, -0.4f, 0.4f), side * from_to(&w->seed, 2.2f, 4.4f));
            w->pieces[0].flat = mul(w->pieces[0].flat, 1.0f / powf(w->grown, 1.4f));        /* how fast it wants to turn, in its own axes */
        }
    }
    if (w->crash) return;
    blast(w, &w->pieces[0], hit, 1.0f, 1);
    for (i = 0; i < w->nholes; i++)
        new_bunch((u32)(w - wrecks), 0, w->holes[i].at, v3(0.5f * w->holes[i].r, 0.0f, 0.5f * w->holes[i].r), from_to(s, 3.0f, 9.0f), 1u + (u32)(rnd(s) * 2.5f), w->grown, s);
    for (i = 0; i < (u32)(11.0f * powf(w->grown, 0.6f)); i++) {     /* and it runs off the rear edges of wings and tail, clear of the smoke */
        vec at = v3(0, 0, 0);
        u8 on = 0;
        if (rear_of(w, from_to(s, 0.97f * w->m.low.x, 0.97f * w->m.high.x), &at, &on))
            new_bunch((u32)(w - wrecks), on, at, v3(0.35f * w->grown, 0.0f, 0.0f), from_to(s, 2.5f, 8.0f), 2u + (u32)(rnd(s) * 3.5f), w->grown, s);
    }
}

static int all_fresh(const mesh *m, int (*fresh)(int)) {
    int i;
    for (i = 0; i < PS2_WRECK_PAINTS; i++) if (m->paints >> i & 1u && !fresh(i)) return 0;
    return m->tris > 0;
}

/* What it looks like: noted from itself, or a better one from another of its type. */
static const known_craft *model_of(u32 slot, u8 type, int (*fresh)(int)) {
    const known_craft *k = known_of(slot, type), *best = k && all_fresh(&k->m, fresh) ? k : NULL;
    u32 i;
    if (best && best->m.tris >= 90u) return best;
    for (i = 0; i < KNOWN; i++)
        if (known[i].used && known[i].type == type && (!best || (known[i].m.tris > best->m.tris && known[i].m.paint[0] == best->m.paint[0]))
            && all_fresh(&known[i].m, fresh)) best = &known[i];
    return best;
}

/* The others are parked: on the ground, or on a ship. */
static int flies(u32 slot, const ps2_wreck_object *o) {
    ps2_land_spot on;
    if (dot(flew[slot], flew[slot]) >= 30.0f * 30.0f) return 1;
    below(o->at[0], o->at[1], &on);
    return o->at[2] - on.high > 40.0;
}

/* Whether a makes room for another wreck rather than b: one that is down before one that still falls, and then the older. */
static int makes_room(const wreck *a, const wreck *b) {
    const int one = !a->used ? 2 : a->pieces[0].gone, two = !b->used ? 2 : b->pieces[0].gone;
    return one != two ? one > two : one < 2 && a->order < b->order;
}

/* The game holds one that has flown into the ground right there, with its nose on it: the steeper it came down the higher is
   its middle.  A player's own keeps its speed in the replay all the same. */
static int in_ground(const ps2_wreck_object *o) {
    ps2_land_spot on;
    below(o->at[0], o->at[1], &on);
    return o->at[2] - on.high < 12.0 + 8.0 * fmax(-o->turn[2][2], 0.0) && (!o->kind || o->speed[0] * o->speed[0] + o->speed[1] * o->speed[1] + o->speed[2] * o->speed[2] < 5.0 * 5.0);
}

/* o: when it was last whole. */
static void begin(u32 slot, const ps2_wreck_object *o, const ps2_wreck_object *now, int (*fresh)(int)) {
    const known_craft *k = known_of(slot, o->type), *best = model_of(slot, o->type, fresh);
    wreck *w = NULL;
    piece *b;
    u32 i;
    if (!flies(slot, o)) return;
    for (i = 0; i < PS2_WRECK_MOST; i++) {
        if (wrecks[i].used && wrecks[i].slot == slot) wrecks[i].slot = 0xFFFFFFFFu;
        if (!w || makes_room(&wrecks[i], w)) w = &wrecks[i];
    }
    for (i = 0; i < STRANDS; i++) if (strands[i].wreck == (u32)(w - wrecks)) strands[i].used = 0;
    memset(w, 0, offsetof(wreck, m));
    w->ncuts = w->npieces = w->nbits = w->nextras = w->nholes = w->owns = 0;
    memset(w->pieces, 0, sizeof w->pieces);
    memset(w->shards, 0, sizeof w->shards);
    w->used = w->follow = 1;
    w->over = 32.0f;
    w->order = ++begun;
    w->slot = slot;
    w->type = o->type;
    w->mine = !o->kind;
    w->crash = (u8)in_ground(now);
    w->seed = slot * 7919u + (u32)(s32)floor(o->at[0] * 0.5) * 31u + (u32)(s32)floor(o->at[1] * 0.5) * 17u + 12345u;
    for (i = 0; i < 4u; i++) rnd(&w->seed);
    w->number = w->seed >> 20;
    w->oil = w->seed ^ 0x5A5A5A5Au;
    w->half = 5.0f;
    w->length = 15.0f;
    w->grown = 1.0f;
    w->glow = 1.0f;
    memcpy(w->home, o->at, sizeof w->home);
    memcpy(w->was, o->at, sizeof w->was);
    b = &w->pieces[0];
    w->npieces = 1;
    b->used = b->free = 1;
    b->speed = flew[slot];
    b->turn.x = v3(o->turn[0][0], o->turn[0][1], o->turn[0][2]);
    b->turn.y = v3(o->turn[1][0], o->turn[1][1], o->turn[1][2]);
    b->turn.z = v3(o->turn[2][0], o->turn[2][1], o->turn[2][2]);
    if (k && picture - k->seen < 4u) b->turn = k->turn;
    b->slow = 0.37f;            /* as the game slows what a missile has hit */
    b->fall = 1.0f;
    b->soot = from_to(&w->seed, 0.62f, 0.9f);
    b->round = 5.0f;
    b->spin = mul(b->turn.x, from_to(&w->seed, -0.3f, 0.8f));
    w->waiting = 1;
    if (best) {
        choose_mesh(w, best);
        build(w);
    }
    if (w->crash) {
        w->waiting = 0;
        comes_down(w, b, 1, NULL);
    }
}

/* ---- time ---- */

/* The air behind it is stirred up: a trail winds, and no two in the same way.  How fast it goes aside after so many seconds. */
static vec winding(vec way, float seconds, float own, float wild) {
    const vec side = unit(cross(way, v3(0.1f, 0.2f, 1.0f))), up = unit(cross(side, way));
    return add(mul(side, wild * (sinf(7.3f * seconds + own) + 0.6f * sinf(12.7f * seconds + 2.1f * own))), mul(up, wild * (sinf(8.9f * seconds + 1.3f * own) + 0.6f * sinf(11.3f * seconds + 0.7f * own))));
}

/* For how many seconds it burns there.  The great fire does as long as there is a wreck: its smoke shows from far away where that falls. */
static float burns(const wreck *w, const cut *c, int stump) { return !stump ? c->burn : c->fire == 1.0f ? w->over - c->open : 2.6f * c->burn; }

static void burn_at(wreck *w, const cut *c, int stump, u32 turn) {
    u32 *s = &w->seed;
    const float g = w->grown * sqrtf(c->fire), since = w->age - c->open;
    const int all = stump && c->fire == 1.0f;                       /* the great fire comes from everywhere around the tear, the others from two of its corners */
    const piece *p;
    float fast, low = 1e9f, high = -1e9f, gap = stump ? 4.0f : 2.0f;            /* gap: steps until the next one from there */
    u32 r = (u32)(rnd(s) * 0.9999f * (float)c->rims), part = 0, i;
    float left = held((burns(w, c, stump) - since) / 1.5f, 0.0f, 1.0f);
    vec m, v, u, winds, then;                                       /* then: how the next one from there winds */
    double at[3];
    puff *q;
    int k;
    if (!c->rims || left <= 0.0f || (stump && !all && turn % 2u)) return;
    if (all) {          /* from a wide one several trails side by side, one place after the other, or single puffs would fly there */
        u32 parts;
        for (i = 0; i < c->rims; i++) if (on_body(w, c, i)) low = fminf(low, dot(c->u, c->rim[i].at)), high = fmaxf(high, dot(c->u, c->rim[i].at));
        parts = (u32)held((high - low) / (3.6f * g) + 0.6f, 1.0f, 4.0f);
        part = turn % parts;
        gap = (float)parts;
        for (i = 0; i < c->rims; i++, r = (r + 1u) % c->rims)       /* each begins in the middle of its part of the tear */
            if (on_body(w, c, r) && (parts < 2u || fabsf((dot(c->u, c->rim[r].at) - low) / fmaxf(high - low, 1e-3f) * gap - (float)part - 0.5f) < 0.25f)) break;
    } else r = stump ? c->rims * (5u + 8u * (turn >> 1 & 1u)) / 16u : c->rims * (1u + 2u * (turn & 1u)) / 4u;
    if (!(p = holder(w, c, &r, stump))) return;
    fast = size_of(p->speed);
    m = edge_of(c, r, stump, 0.25f * c->size);
    world_at(w, p, m, at);
    v = speed_at(p, m);
    /* it goes on as the piece does, but does not turn with it: so it stays on the way the tear has come */
    u = add(mul(p->speed, 0.88f), mul(any_way(s), (all ? from_to(s, 0.2f, 1.5f) : from_to(s, 0.1f, 0.6f)) * g));
    if (all) {          /* one is a little behind another, but never so far that there is a gap */
        const float back = rnd(s) * fminf(0.6f * TICK * fast, 2.0f);
        u = more(u, unit(p->speed), from_to(s, -1.0f, 1.0f) * fminf(0.03f * fast, 6.0f));
        for (k = 0; k < 3; k++) at[k] -= ((float *)&p->speed)[k] / fmaxf(fast, 1.0f) * back;
    }
    {   const float own = 1.7f * (float)(w->number & 255u) + 2.3f * (float)(c - w->cuts) + (stump ? 0.0f : 4.1f) + 1.9f * (float)(all ? part : r & 63u), wild = (stump ? 5.0f : 3.0f) * sqrtf(g);
        winds = winding(p->speed, w->age, own, wild);
        then = winding(p->speed, w->age + gap * TICK, own, wild);
    }
    {   const float large = rnd(s);
        q = new_puff(w, at, u,
                     (stump ? 0.26f + 0.36f * large * large : 0.12f + 0.12f * large) * g * mixf(0.6f, 1.0f, left), stump ? from_to(s, 2.7f, 5.4f) : from_to(s, 1.8f, 3.6f),
                     (stump ? from_to(s, 0.05f, 0.10f) : from_to(s, 0.03f, 0.06f)) * mixf(0.4f, 1.0f, left)
                     + (stump ? 0.5f : 0.25f) * expf(-since / 0.10f) + 0.7f * expf(-(w->age - w->fire) / 0.18f), s);        /* what is there when it breaks burns with the fireball */
        q->grow = (stump ? 2.0f + 1.0f * large : 1.1f + 0.6f * large) * g;
        q->solid = all ? 0.26f / sqrtf(gap) : 0.42f;
        q->trail = 1;
        q->brief = turn / (u32)gap & 1u;
        if (q->brief) q->life = BRIEF;
        q->next = gap * TICK;
        q->slow = all ? from_to(s, 3.1f, 3.9f) : from_to(s, 3.45f, 3.55f);      /* much alike, or the trail has gaps */
    }
    q->along = mul(add(mul(all ? v : u, TICK * gap), mul(sub(then, winds), 1.0f / q->slow)), all ? 2.0f : 1.5f);    /* until the next one, and over it */
    q->aside = mul(sub(v, u), TICK * gap * 1.2f);
    q->speed = add(q->speed, winds);
    q->tongue = (stump ? from_to(s, 0.5f, 1.0f) : 0.3f) * g;
    if (rnd(s) < 0.35f * left) {
        world_at(w, p, m, at);
        new_spark(w, at, add(mul(v, 0.9f), mul(any_way(s), from_to(s, 3.0f, 14.0f))), from_to(s, 0.2f, 0.7f), from_to(s, 0.010f, 0.022f) * sqrtf(g), from_to(s, 1.0f, 3.0f));
    }
}

static void move_piece(wreck *w, piece *p, int body) {
    const double was[3] = { p->at[0], p->at[1], p->at[2] };
    const float fast = size_of(p->speed);
    ps2_land_spot on;
    int k;
    if (p->down > 0.0f) {
        for (k = 0; k < 3; k++) p->at[k] += ((float *)&p->speed)[k] * TICK;
        turn_by(&p->turn, mul(p->spin, TICK));
        p->gone = (p->down += TICK) > 0.5f;
        return;
    }
    if (body) {
        vec want = out_of(&p->turn, p->flat), lean = cross(p->turn.z, unit(p->speed));      /* its nose follows its way */
        float soon = 1.0f - expf(-TICK * 1.1f);
        want = more(want, lean, 0.9f);
        p->spin = add(p->spin, mul(sub(want, p->spin), soon));
    } else {
        vec flat = out_of(&p->turn, p->flat);
        float hold = dot(unit(p->speed), flat);
        p->speed = more(p->speed, flat, -hold * fabsf(hold) * held(fast / 60.0f, 0.0f, 1.0f) * 26.0f * TICK);     /* the air pushes on its large side */
        p->spin = mul(p->spin, expf(-TICK * 0.10f));
    }
    {   const float keep = expf(-p->slow * TICK), most = body ? 210.0f : 75.0f;    /* what the game lets fall itself comes down that fast */
        p->speed.x *= keep;
        p->speed.y *= keep;
        p->speed.z = p->speed.z * (body ? 1.0f : expf(-0.12f * TICK)) - 9.81f * p->fall * TICK;
        if (p->speed.z < -most) p->speed.z += (-most - p->speed.z) * 0.02f;
    }
    turn_by(&p->turn, mul(p->spin, TICK));
    for (k = 0; k < 3; k++) p->at[k] += ((float *)&p->speed)[k] * TICK;
    below(w->home[0] + p->at[0], w->home[1] + p->at[1], &on);
    if (w->home[2] + p->at[2] < on.high) comes_down(w, p, body, was);
}

/* A sheet of skin comes down: a small spurt, where somebody may see it. */
static void lands(const double at[3], const ps2_land_spot *on, float r, u32 *s) {
    const double here[3] = { at[0], at[1], on->high };
    u32 i;
    for (i = 0; i < 2u; i++) {
        const double x = at[0] - eyes[i].at[0], y = at[1] - eyes[i].at[1], z = at[2] - eyes[i].at[2];
        if (eyes[i].known && x * x + y * y + z * z <= 1500.0 * 1500.0) break;
    }
    if (i == 2u) return;
    if (on->water) spike(here, more(v3(0, 0, 1), any_way(s), 0.25f), from_to(s, 4.0f, 8.0f) * sqrtf(r), from_to(s, 0.6f, 1.0f) * sqrtf(r), from_to(s, 0.6f, 0.9f), WATER, 0.0f, s);
    else cloud(here, mul(v3(on->way[0], on->way[1], on->way[2]), 1.2f), 1.8f * sqrtf(r), 0.4f, from_to(s, 1.0f, 1.8f), EARTH, packed(on->colour), s);
}

static void tick_wreck(wreck *w) {
    u32 i, turn;
    w->age += TICK;
    if (w->mist > 0.0f) w->mist = w->mist > 6.0f ? 0.0f : w->mist + TICK;
    w->glow *= expf(-TICK / 0.16f);
    turn = (u32)(w->age * 60.0f + 0.5f);
    for (i = 0; i < w->npieces; i++) if (w->pieces[i].free && !w->pieces[i].gone) {
        move_piece(w, &w->pieces[i], i == 0);
        w->over = fmaxf(w->over, w->age + TICK);                /* it lasts until all of it is down, and a little longer (comes_down) */
    }
    for (i = 0; i < SHARDS; i++) {
        shard *o = &w->shards[i];
        const float keep = expf(-o->slow * TICK);
        int k;
        if (!o->used) continue;
        o->speed = v3(o->speed.x * keep, o->speed.y * keep, o->speed.z * keep - 9.81f * 0.8f * TICK);
        turn_by(&o->turn, mul(o->axis, o->spin * TICK));
        for (k = 0; k < 3; k++) o->at[k] += ((float *)&o->speed)[k] * TICK;
        {   const double at[3] = { w->home[0] + o->at[0], w->home[1] + o->at[1], w->home[2] + o->at[2] };
            ps2_land_spot on;
            below(at[0], at[1], &on);
            if (at[2] < on.high) { o->used = 0; lands(at, &on, o->round, &w->seed); }
            else if ((o->age += TICK) > 14.0f) o->used = 0;
        }
    }
    for (i = 0; i < w->ncuts; i++) {
        cut *c = &w->cuts[i];
        if (c->ok && !c->done && w->age >= c->open && w->pieces[c->from].free && w->pieces[c->from].down <= 0.0f && !w->pieces[c->from].gone) open_cut(w, i);
        if (!c->done) continue;
        burn_at(w, c, 1, turn);
        burn_at(w, c, 0, turn + i);
    }
    if (w->age > w->over) w->used = 0;
}

static void tick_air(void) {
    u32 i;
    int k;
    for (i = 0; i < FLASHES; i++) if (flashes[i].used) {
        flash *p = &flashes[i];
        if ((p->age += TICK) > 0.8f) p->used = 0;
        p->speed = mul(p->speed, expf(-p->slow * TICK));
        for (k = 0; k < 3; k++) p->at[k] += ((float *)&p->speed)[k] * TICK;
    }
    for (i = 0; i < BRANDS; i++) {
        brand *p = &brands[i];
        if (!p->used) continue;
        if ((p->age += TICK) >= p->life) { p->used = 0; continue; }
        p->speed = mul(p->speed, expf(-p->slow * TICK));
        p->speed.z -= 9.81f * TICK;
        for (k = 0; k < 3; k++) p->at[k] += ((float *)&p->speed)[k] * TICK;
        {   const float left = 1.0f - p->age / p->life;
            puff *q = puff_at(p->at, mul(p->speed, 0.6f), p->r * from_to(&p->seed, 0.8f, 1.2f), from_to(&p->seed, 0.8f, 1.5f), from_to(&p->seed, 0.03f, 0.07f), &p->seed);
            q->grow = p->r * 1.3f;
            q->solid = 0.5f * ease(0.0f, 0.4f, left);
            q->trail = 1;
            q->next = TICK;
            q->slow = 4.0f;
            q->along = mul(p->speed, 1.6f * TICK);
        }
    }
    for (i = 0; i < PUFFS; i++) {
        puff *p = &puffs[i];
        if (!p->used) continue;
        if ((p->age += TICK) >= p->life) { p->used = 0; continue; }
        p->speed = mul(p->speed, expf(-p->slow * TICK));
        p->speed.z += p->lift * TICK;
        for (k = 0; k < 3; k++) p->at[k] += ((float *)&p->speed)[k] * TICK;
    }
    for (i = 0; i < DROPS; i++) {
        drop *p = &drops[i];
        if (!p->used) continue;
        if ((p->age += TICK) >= p->life) { p->used = 0; continue; }
        p->speed = mul(p->speed, expf(-p->slow * TICK));
        p->speed.z -= 9.81f * TICK;
        for (k = 0; k < 3; k++) p->at[k] += ((float *)&p->speed)[k] * TICK;
    }
    for (i = 0; i < SPARKS; i++) {
        spark *p = &sparks[i];
        if (!p->used) continue;
        if ((p->age += TICK) >= p->life) { p->used = 0; continue; }
        p->speed = mul(p->speed, expf(-p->slow * TICK));
        p->speed.z -= 9.81f * TICK;
        for (k = 0; k < 3; k++) p->at[k] += ((float *)&p->speed)[k] * TICK;
    }
    for (i = 0; i < JETS; i++) {
        jet *p = &jets[i];
        if (!p->used) continue;
        if ((p->age += TICK) >= p->life) { p->used = 0; continue; }
        p->speed = mul(p->speed, expf(-1.5f * TICK));
        for (k = 0; k < 3; k++) p->at[k] += ((float *)&p->speed)[k] * TICK;
    }
}

/* What tears off a strand. */
static void shed(const bead *b, float apart, float life, float r, u32 *s) {
    new_drop(b->at, more(b->speed, any_way(s), apart), life, r, from_to(s, 0.8f, 3.0f), (u32)(rnd(s) * 65535.0f));
    drops[(next_drop - 1u) % DROPS].ran = 1;
}

/* How thick a strand is at a bead of this age, 0 where it has torn.  A thin strand of any liquid gathers where there is more of it, and where
   there is less it gets ever thinner, until it tears. */
static float thick_at(const bead *b, float age) {
    const float f = 1.0f + (0.30f + 2.0f * ease(0.04f, 0.42f, age)) * b->knot;
    return f < 0.16f ? 0.0f : b->r * fminf(f, 1.6f);
}

static void tick_oil(void) {
    u32 i;
    int k;
    for (i = 0; i < STRANDS; i++) {
        strand *t = &strands[i];
        wreck *w;
        piece *p;
        float keep;
        u32 j, *s;
        if (!t->used) continue;
        w = &wrecks[t->wreck];
        s = &w->oil;
        p = &w->pieces[root_of(w, t->piece)];
        t->age += TICK;
        {   /* the air holds it back just so much more than what it runs from that it gets as long as it should; half of that it does at once */
            const float whole = BEADS * TICK, fast = size_of(speed_at(p, t->root));
            keep = expf(-(p->slow + held(t->far / (fmaxf(fast, 1.0f) * whole * whole), 0.1f, 5.0f)) * TICK);
        }
        for (j = 0; j < t->beads; j++) {
            bead *b = &t->b[(t->head + BEADS - j) % BEADS];
            b->speed = mul(b->speed, keep);
            b->speed.z -= 9.81f * TICK;
            for (k = 0; k < 3; k++) b->at[k] += ((float *)&b->speed)[k] * TICK;
        }
        if (t->beads) {                                 /* by the end of it the pieces are drops */
            const bead *b = &t->b[(t->head + BEADS - (t->beads - 1u)) % BEADS];
            const float old = t->age - b->born, thick = thick_at(b, old);
            if (old > (BEADS - 0.5f) * TICK) {
                if (thick > 0.0f && rnd(s) < 0.8f) shed(b, from_to(s, 0.3f, 3.0f), from_to(s, 0.6f, 2.0f), thick * from_to(s, 0.6f, 1.1f), s);
                t->beads--;
            }
        }
        if (t->age > t->flow || !w->used || p->gone) { if (!t->beads) t->used = 0; continue; }
        {   bead *b;
            double at[3];
            const vec whirl = sub(speed_at(p, t->root), p->speed);
            const float fast = fmaxf(size_of(whirl), 6.0f), left = held((t->flow - t->age) / (0.35f * t->flow), 0.0f, 1.0f);
            vec v = more(p->speed, whirl, 6.0f / fast);         /* off what spins it would fly in great rings, so the air takes most of that at once */
            if (t->beads && size_of(sub(v, t->went)) > 4.0f) t->on = 0, t->turn = from_to(s, 0.03f, 0.2f);      /* a jerk tears it off, or it would have a sharp bend */
            t->went = v;
            if ((t->turn -= TICK) <= 0.0f) {            /* it comes in spurts; the less is left, the fewer and the shorter */
                t->on = !t->on;
                t->turn = t->on ? from_to(s, 0.08f, 0.50f) * mixf(0.3f, 1.0f, left) * 6.0f / fast : from_to(s, 0.03f, 0.28f) * mixf(3.0f, 1.0f, left);
                t->lean = mul(any_way(s), from_to(s, 0.0f, 0.06f) * t->far);
                t->knot = 0.6f;                         /* most of all it gathers at its tip */
            }
            t->bend = more(mul(t->bend, 0.6f), any_way(s), 0.006f * t->far);
            if (rnd(s) < 0.35f) t->to = from_to(s, -1.0f, 1.0f);
            t->knot = mixf(t->knot, t->to, 0.5f);
            t->head = (t->head + 1u) % BEADS;
            if (t->beads < BEADS) t->beads++;
            b = &t->b[t->head];
            world_at(w, p, t->root, at);
            for (k = 0; k < 3; k++) b->at[k] = w->home[k] + at[k];
            v = mul(v, 1.0f - fminf(0.5f * t->far / (BEADS * TICK * fmaxf(size_of(v), 1.0f)), 0.9f));     /* torn off, or it would stand out sideways first */
            b->speed = add(add(v, out_of(&p->turn, t->aside)), add(t->lean, t->bend));
            b->r = t->on ? t->r * mixf(0.4f, 1.0f, left) * from_to(s, 0.85f, 1.15f) : 0.0f;
            b->knot = 0.65f * t->knot + from_to(s, -0.6f, 0.6f);
            b->born = t->age;
            if (t->on && rnd(s) < 0.13f) {              /* and some of it sprays off */
                const float large = rnd(s);
                shed(b, from_to(s, 0.8f, 7.0f), from_to(s, 0.4f, 1.3f), (0.012f + 0.065f * large * large * large) * powf(w->grown, 0.2f), s);
            }
        }
    }
    for (i = 0; i < 2u; i++) if (eyes[i].splash.much > 0.0f && (eyes[i].splash.age += TICK) > 4.4f) eyes[i].splash.much = 0.0f;
}

/* How fast the camera goes: what flies by is drawn out by that.  The clock may be a step ahead of the camera, so it is
   smoothed, or the streaks would point another way for a picture.  Where the camera jumps, once or picture after
   picture, it is taken to go with the nearest wreck until two pictures in a row say the same. */
static void watch(const ps2_cloud_camera *cam, u32 ticks) {
    double best = 3000.0 * 3000.0;
    int lost = !me->known, k;
    u32 i;
    if (lost) me->known = 1;
    else if (ticks) {
        double now[3], apart = 0.0, off = 0.0;
        for (k = 0; k < 3; k++) {
            const double by = cam->at[k] - me->at[k] - me->speed[k] * (ticks * TICK);
            off += by * by;
            now[k] = (cam->at[k] - me->at[k]) / (ticks * TICK);
            apart += (now[k] - me->now[k]) * (now[k] - me->now[k]);
        }
        if (off > 25.0 * 25.0) me->splash.much = 0.0f;  /* another camera: the oil was on the lens of the one before */
        lost = me->known < 2 || apart > 500.0 * 500.0;
        if (!lost) {
            const double part = me->known == 2 ? 1.0 : 1.0 - pow(0.6, ticks);
            for (k = 0; k < 3; k++) me->speed[k] += (now[k] - me->speed[k]) * part;
        }
        me->known = lost ? 2 : 3;
        memcpy(me->now, now, sizeof me->now);
    }
    memcpy(me->at, cam->at, sizeof me->at);
    if (!lost) return;
    memset(me->speed, 0, sizeof me->speed);
    for (i = 0; i < PS2_WRECK_MOST; i++) {
        const wreck *w = &wrecks[i];
        double far = 0.0;
        if (!w->used) continue;
        for (k = 0; k < 3; k++) far += (w->home[k] + w->pieces[0].at[k] - cam->at[k]) * (w->home[k] + w->pieces[0].at[k] - cam->at[k]);
        if (far >= best) continue;
        best = far;
        for (k = 0; k < 3; k++) me->speed[k] = ((const float *)&w->pieces[0].speed)[k];
    }
}

/* Some of what is in the air lands on the lens.  A new splash wipes away what is left of an old one. */
static void spatter(void) {
    float much = 0.0f;
    u32 i, number = 0;
    for (i = 0; i < PS2_WRECK_MOST; i++) {
        wreck *w = &wrecks[i];
        const double x = w->burst[0] - me->at[0], y = w->burst[1] - me->at[1], z = w->burst[2] - me->at[2];
        const float far = (float)sqrt(x * x + y * y + z * z), round = 15.0f + 40.0f * (1.0f - expf(-w->mist / 0.5f)) * powf(w->grown, 0.5f);
        if (!w->used || w->mist <= 0.0f || far > round || w->wet >> (me - eyes) & 1u) continue;
        much = fmaxf(much, (1.0f - 0.6f * far / round) * (1.0f - 0.09f * w->mist));
        number = w->number + 61u * w->splashes++;       /* no two alike */
        w->wet |= 1u << (me - eyes);
    }
    for (i = 0; i < DROPS; i++) {
        const drop *d = &drops[i];
        const double x = d->at[0] - me->at[0], y = d->at[1] - me->at[1], z = d->at[2] - me->at[2];
        if (d->used && !(d->seed >> 25 & 3u) && x * x + y * y + z * z < 9.0 * 9.0) much += 0.12f;
    }
    if (much <= 0.1f || (me->splash.much > 0.0f && me->splash.age < 4.2f)) return;
    me->splash.much = fminf(much, 1.0f);
    me->splash.age = 0.0f;
    me->splash.number = (number ? number : me->splash.number + 1u) & 255u;
}

/* The game goes on moving what a missile has hit: the body stays with it.  Once it is gone there, the body
   flies on by itself. */
static void follow(wreck *w, const ps2_wreck_object *o, u32 ticks) {
    piece *b = &w->pieces[0];
    double moved = 0.0, way;
    int k;
    if (!w->follow || !ticks) return;
    if (o->hp > 0 || o->kind > 1u) { w->follow = 0; return; }
    for (k = 0; k < 3; k++) moved += (o->at[k] - w->was[k]) * (o->at[k] - w->was[k]);
    moved = sqrt(moved);
    way = size_of(b->speed) * TICK * ticks;
    if (moved > 0.2 * way && moved < 5.0 * way + 3.0) {
        vec v = v3((float)((o->at[0] - w->was[0]) / (ticks * TICK)), (float)((o->at[1] - w->was[1]) / (ticks * TICK)), (float)((o->at[2] - w->was[2]) / (ticks * TICK)));
        const vec said = v3((float)o->speed[0], (float)o->speed[1], (float)o->speed[2]);
        const float came = size_of(v), as = size_of(said);
        if (as > 0.3f * came && as < 3.0f * came && dot(v, said) > 0.9f * came * as) v = said;      /* the game's own word for it */
        for (k = 0; k < 3; k++) b->at[k] = o->at[k] - w->home[k];
        b->speed = v;
        w->still = 0;
    } else if (++w->still > 1) {
        ps2_land_spot on;
        below(o->at[0], o->at[1], &on);
        if (o->at[2] - on.high < 12.0 && !b->gone && b->down <= 0.0f) {         /* the game holds it where it has come down */
            for (k = 0; k < 3; k++) b->at[k] = o->at[k] - w->home[k];
            comes_down(w, b, 1, NULL);
        } else if (w->still > 2) w->follow = 0;
    }
    memcpy(w->was, o->at, sizeof w->was);
}

/* The game explodes once more at a wreck: another missile has hit it, or it is about to take it away.  Then it breaks up further. */
static void burst_again(const double at[3], float size) {
    wreck *w = NULL;
    double near = BESIDE;
    vec from = { 0, 0, 0 };
    u32 i;
    for (i = 0; i < PS2_WRECK_MOST; i++) if (wrecks[i].used && !wrecks[i].waiting && !wrecks[i].pieces[0].gone && wrecks[i].pieces[0].down <= 0.0f) {
        const double *m = wrecks[i].pieces[0].at, *h = wrecks[i].home;
        const vec off = v3((float)(at[0] - h[0] - m[0]), (float)(at[1] - h[1] - m[1]), (float)(at[2] - h[2] - m[2]));
        if (size_of(off) < near) { near = size_of(off); from = off; w = &wrecks[i]; }
    }
    if (!w || w->age < 0.25f) return;               /* that one has begun it */
    for (i = 0; i < w->ncuts; i++) if (w->cuts[i].ok && !w->cuts[i].done) w->cuts[i].open = w->age + 0.05f * i;
    blast(w, &w->pieces[0], mul(unit(into(&w->pieces[0].turn, from)), fminf(size_of(from), 0.5f * w->body)), 0.75f * sqrtf(size), 1);
}

/* ---- a picture ---- */

typedef struct { double at[3], gap; frame turn; int slot; u8 main, like; } place;       /* gap: metres from the aircraft; like: it points the same way */

static void models_place(const ps2_wreck_world *world, const ps2_model_list *l, const ps2_cloud_camera *cam, place *p) {
    u32 i, j;
    int k;
    for (i = l->from; i < l->models; i++) {
        const ps2_model *m = &l->model[i];
        const double ahead = m->place[3][3], x = (m->place[3][0] - (2048.0 + l->aside) * ahead) / cam->fx, y = (m->place[3][1] - 2048.0 * ahead) / cam->fy;
        double near = 1e30;
        for (k = 0; k < 3; k++) p[i].at[k] = cam->at[k] + (x * cam->right[k] + y * cam->down[k] + ahead * cam->ahead[k]) / UNITS;
        p[i].turn.x = v3(m->turn[0][0], m->turn[0][2], -m->turn[0][1]);
        p[i].turn.y = v3(m->turn[1][0], m->turn[1][2], -m->turn[1][1]);
        p[i].turn.z = v3(m->turn[2][0], m->turn[2][2], -m->turn[2][1]);
        p[i].slot = -1;
        p[i].main = p[i].like = 0;
        for (j = 0; j < world->count; j++) {
            const ps2_wreck_object *o = &world->object[j];
            double d = 0.0;
            if (o->kind > 1u) continue;
            for (k = 0; k < 3; k++) d += (o->at[k] - p[i].at[k]) * (o->at[k] - p[i].at[k]);
            if (d < near) { near = d; p[i].slot = (int)j; }
        }
        if (p[i].slot >= 0) {
            const ps2_wreck_object *o = &world->object[p[i].slot];
            p[i].gap = sqrt(near);
            if (near > 32.0 * 32.0) p[i].slot = -1;
            else p[i].like = dot(p[i].turn.z, v3(o->turn[2][0], o->turn[2][1], o->turn[2][2])) > 0.985f;
            p[i].main = p[i].like && near < 1.0;
        }
    }
}

u32 ps2_wreck_fits(const ps2_wreck_world *world, const ps2_model_list *l, const ps2_cloud_camera *cam) {
    static place where[PS2_MODEL_MOST];
    u32 i, n = 0;
    if (!world->count || !cam->ok) return 0;
    models_place(world, l, cam, where);
    for (i = l->from; i < l->models; i++) n += where[i].main && where[i].gap < 0.2 + 0.0003 * l->model[i].place[3][3] / UNITS;
    return n;
}

/* Now and then the memory was read a step after the picture was made, or before: then all aircraft are drawn
   that far from where they should be.  Returns by how many steps. */
static int drawn_apart(const ps2_wreck_world *world, const ps2_model_list *l, const place *p) {
    u32 i, votes[3] = {0};
    for (i = l->from; i < l->models; i++) if (p[i].slot >= 0) {
        const ps2_wreck_object *o = &world->object[p[i].slot];
        const int n = steps_apart(o->at, p[i].at, o->speed);
        if (o->still < STILL && n >= -1 && n <= 1 && p[i].like) votes[n + 1]++;
    }
    return votes[0] > votes[1] && votes[0] > votes[2] ? -1 : votes[2] > votes[1] && votes[2] > votes[0] ? 1 : 0;
}

/* Whether a model belongs to an aircraft that is torn: its body, or what was fixed to that.  w: its wreck, if there is one still. */
static u8 of_torn(const ps2_wreck_world *world, const place *p, const wreck *w) {
    const ps2_wreck_object *o = &world->object[p->slot];
    const known_craft *c = known_of((u32)p->slot, o->type);
    vec off = v3((float)(p->at[0] - o->at[0]), (float)(p->at[1] - o->at[1]), (float)(p->at[2] - o->at[2]));
    u32 i;
    if (p->like && p->gap < 5.0) return 1;
    if (c) off = into(&c->turn, off);
    for (i = 0; w && i < w->owns; i++) if (size_of(sub(w->own[i], off)) < 0.8f) return 1;
    for (i = 0; c && i < c->owns; i++) if (size_of(sub(c->own[i], off)) < 0.8f) return 1;
    return 0;
}

/* Notes what an aircraft looks like now. */
static void note(const ps2_wreck_world *world, const ps2_model_list *l, const ps2_cloud_camera *cam, const place *p, u32 body,
                 int (*paint)(u32)) {
    static mesh now;
    const u32 slot = (u32)p[body].slot;
    const ps2_wreck_object *o = &world->object[slot];
    known_craft *k = known_of(slot, o->type);
    double far = 0.0;
    u32 i, j, tris = 0;
    int c, steady;
    vec part[PARTS];
    u32 from[PARTS], parts = 0;
    if (o->speed[0] * o->speed[0] + o->speed[1] * o->speed[1] + o->speed[2] * o->speed[2] < 400.0) return;
    for (c = 0; c < 3; c++) far += (o->at[c] - cam->at[c]) * (o->at[c] - cam->at[c]);
    if (far < 7.0 * 7.0) return;                    /* from the pilot's seat */
    if (!k) {
        for (i = 0; i < KNOWN; i++) if (!known[i].used || !k || (k->used && known[i].seen < k->seen)) { k = &known[i]; if (!k->used) break; }
        k->used = 1;
        k->slot = slot;
        k->type = o->type;
        k->m.tris = 0;
        k->parts[0] = k->owns = 0;
        k->taken = 0;
        k->seen = 0;
    }
    if (k->seen != picture) {                       /* else the other player has seen it already */
        memcpy(k->part[1], k->part[0], sizeof *k->part);
        k->parts[1] = k->parts[0];
        k->before = k->seen;
    }
    steady = k->before + 1u == picture;
    for (i = l->from; i < l->models; i++) if (p[i].slot == (int)slot && !p[i].main && parts < PARTS) {
        vec off = v3((float)(p[i].at[0] - p[body].at[0]), (float)(p[i].at[1] - p[body].at[1]), (float)(p[i].at[2] - p[body].at[2]));
        part[parts] = into(&p[body].turn, off);
        from[parts++] = i;
    }
    for (i = l->from; i < l->models; i++) if (p[i].slot == (int)slot && p[i].main)
        for (j = 0; j < l->model[i].count; j++) tris += l->strip[l->model[i].first + j].count - 2u;
    /* far away it is only a picture of itself: two triangles */
    if (tris >= 24u && (tris > k->m.tris || (picture - k->taken > 40u && 10u * tris >= 7u * k->m.tris) || (picture - k->taken < 3u && steady))) {
        static const frame same = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };
        now.tris = 0;
        now.paints = 0;
        k->owns = 0;
        for (i = l->from; i < l->models; i++) if (p[i].slot == (int)slot && p[i].main) take(l, &l->model[i], &same, v3(0, 0, 0), &now, paint);
        for (i = 0; i < parts && now.tris; i++) {   /* parts with a place of their own, if they stay with it */
            frame f;
            for (j = 0; j < k->parts[1]; j++) if (steady && size_of(sub(k->part[1][j], part[i])) < 0.35f) break;
            if (j == k->parts[1] || size_of(part[i]) > 1.2f * fmaxf(k->m.high.z - k->m.low.z, 12.0f)) continue;
            f.x = into(&p[body].turn, p[from[i]].turn.x);
            f.y = into(&p[body].turn, p[from[i]].turn.y);
            f.z = into(&p[body].turn, p[from[i]].turn.z);
            take(l, &l->model[from[i]], &f, part[i], &now, paint);
            k->own[k->owns++] = part[i];
        }
        if (now.tris) {
            u32 taken = tris > k->m.tris || picture - k->taken > 40u ? picture : k->taken;
            memcpy(now.sheet, k->m.sheet, sizeof now.sheet);
            j = now.tris == k->m.tris ? k->m.checked : 0u;
            memcpy(&k->m, &now, sizeof now);
            bound(&k->m);
            k->m.checked = j;
            k->taken = taken;
        }
    }
    sheets(&k->m, 24);
    memcpy(k->part[0], part, parts * sizeof *part);
    k->parts[0] = parts;
    k->turn = p[body].turn;
    k->seen = picture;
}

static void step(void) {                /* what is new comes from where the pieces are then, or it would fly ahead of them */
    u32 j;
    tick_air();
    for (j = 0; j < PS2_WRECK_MOST; j++) if (wrecks[j].used) tick_wreck(&wrecks[j]);
    tick_oil();
    tick_sites();
}

void ps2_wreck_picture(const ps2_wreck_world *world, const ps2_model_list *l, const ps2_cloud_camera *cam,
                       int (*paint)(u32 draw), int (*fresh)(int paint), u8 *hide) {
    static place where[PS2_MODEL_MOST];
    static ps2_wreck_world then;
    u32 i, j, t, ticks;
    int k, apart;
    memset(hide, 0, l->models);
    if (!world->count || world->scene != last.scene) ps2_wreck_reset();
    if (!world->count) return;
    models_place(world, l, cam, where);
    if ((apart = drawn_apart(world, l, where)) != 0) {
        then = *world;
        then.clock += (u32)apart;
        for (i = 0; i < then.count; i++) if (then.object[i].kind <= 1u)
            for (k = 0; k < 3; k++) then.object[i].at[k] += then.object[i].speed[k] * apart / 60.0;
        world = &then;
        models_place(world, l, cam, where);
    }
    if (!started) {
        last = *world;
        for (i = 0; i < 2u; i++) eyes[i].clock = world->clock;
        started = 1;
    }
    if ((s32)(world->clock - last.clock) < 0) world = &last;        /* an older picture than the one before */
    ticks = world->clock - last.clock;
    if (me == eyes) picture++;                          /* the second camera's is the same one */
    for (t = 2; t < ticks && t < 30u; t++) step();      /* after a gap, what breaks now has not been broken all the time */
    for (i = 0; i < world->count; i++) {
        const ps2_wreck_object *o = &world->object[i], *was = &last.object[i];
        if (was->hp > 0 && !o->hp && was->kind <= 1u && o->type == was->type && i < last.count) begin(i, was, o, fresh);
        if (o->hp > 0) for (j = 0; j < PS2_WRECK_MOST; j++) if (wrecks[j].used && wrecks[j].slot == i) wrecks[j].slot = 0xFFFFFFFFu;
    }
    for (t = 0; t < ticks && t < 2u; t++) step();
    for (j = 0; j < PS2_WRECK_MOST; j++) if (wrecks[j].used && wrecks[j].slot < world->count) follow(&wrecks[j], &world->object[wrecks[j].slot], ticks);
    for (i = 0; i < PS2_WRECK_BURSTS; i++)
        if (world->burst[i].number && world->burst[i].number != last.burst[i].number) burst_again(world->burst[i].at, world->burst[i].size);
    t = world->clock - me->clock;
    me->clock = world->clock;
    watch(cam, t);
    if (t) spatter();

    if (world == &last) models_place(world, l, cam, where);
    for (i = l->from; i < l->models; i++) if (where[i].main) {
        for (j = l->from; j < i; j++) if (where[j].main && where[j].slot == where[i].slot) break;
        if (j == i) note(world, l, cam, where, i, paint);
    }
    for (j = 0; j < PS2_WRECK_MOST; j++) {
        wreck *w = &wrecks[j];
        known_craft *c;
        if (!w->used || w->slot >= world->count) continue;
        c = known_of(w->slot, w->type);
        if (w->waiting && c && c->m.tris && c->seen == picture && c->taken + 2u <= picture) { choose_mesh(w, c); build(w); }
        if (w->waiting) continue;
        for (i = l->from; i < l->models; i++) if (where[i].slot == (int)w->slot) hide[i] = of_torn(world, &where[i], w);
    }
    for (i = 0; i < world->count; i++) {
        const ps2_wreck_object *o = &world->object[i];
        const vec v = v3((float)o->speed[0], (float)o->speed[1], (float)o->speed[2]);
        if (dot(v, v) > 1200.0f * 1200.0f) continue;            /* it has not flown there: the game has put it elsewhere */
        if (o->type == last.object[i].type && dot(v, v) < 0.9f * dot(flew[i], flew[i])) flew[i] = mul(flew[i], powf(0.97f, (float)(ticks < 4u ? ticks : 4u)));   /* nobody saw when in a longer gap it stopped */
        else flew[i] = v;
    }
    for (i = 0; i < PS2_WRECK_OBJECTS; i++) {
        const ps2_wreck_object *o = &world->object[i];
        const int there = i < world->count && o->kind <= 1u;
        /* a player's own is not seen from the seat, but it is as soon as he is shot down */
        u8 is = there && o->hp > 0 && flies(i, o) && (!o->kind || model_of(i, o->type, fresh));
        /* its wreck had to make room for another one, and the game still lets it fall: it does not get whole again */
        if (there && !o->hp && torn[i] >= 2u && o->type == last.object[i].type) is = 3;
        for (j = 0; j < PS2_WRECK_MOST; j++) if (wrecks[j].used && wrecks[j].slot == i && (!wrecks[j].waiting || !o->kind)) is = 2;
        if (is == 3u) for (j = l->from; j < l->models; j++) if (where[j].slot == (int)i) hide[j] = of_torn(world, &where[j], NULL);
        __atomic_store_n(&torn[i], is, __ATOMIC_RELAXED);
    }
    if (world != &last) last = *world;
}

int ps2_wreck_uses(u32 paint) {
    u32 i;
    for (i = 0; i < PS2_WRECK_MOST; i++) if (wrecks[i].used && wrecks[i].m.tris && wrecks[i].m.paints >> paint & 1u) return 1;
    return 0;
}

void ps2_wreck_forget(u32 paint) {
    u32 i;
    for (i = 0; i < KNOWN; i++) if (known[i].m.paints >> paint & 1u) known[i].m.tris = 0;
}

u32 ps2_wreck_count(void) {
    u32 i, n = 0;
    for (i = 0; i < PS2_WRECK_MOST; i++) n += wrecks[i].used != 0;
    return n;
}

int ps2_wreck_any(void) {
    u32 i;
    for (i = 0; i < SITES; i++) if (sites[i].used) return 1;
    return ps2_wreck_count() != 0;
}

int ps2_wreck_near(const ps2_cloud_camera *cam, const float at[3], double round) {
    double p[3];
    u32 i;
    int k;
    for (k = 0; k < 3; k++) p[k] = cam->at[k] + (at[0] * cam->right[k] + at[1] * cam->down[k] + at[2] * cam->ahead[k]) / UNITS;
    for (i = 0; i < PS2_WRECK_MOST; i++) {
        const wreck *w = &wrecks[i];
        double x = w->home[0] + w->pieces[0].at[0] - p[0], y = w->home[1] + w->pieces[0].at[1] - p[1], z = w->home[2] + w->pieces[0].at[2] - p[2];
        if (w->used && !w->waiting && sqrt(x * x + y * y + z * z) < round * 0.6 * w->length) return 1;
    }
    return 0;
}

/* ---- what is seen ---- */

typedef struct { float m[3][4]; } to_view;      /* from the aircraft's axes to the picture's, in game units */

static vec seen(const ps2_cloud_camera *cam, vec v) {      /* a direction */
    return v3((float)(v.x * cam->right[0] + v.y * cam->right[1] + v.z * cam->right[2]),
              (float)(v.x * cam->down[0] + v.y * cam->down[1] + v.z * cam->down[2]),
              (float)(v.x * cam->ahead[0] + v.y * cam->ahead[1] + v.z * cam->ahead[2]));
}
static vec seen_at(const ps2_cloud_camera *cam, const double at[3]) {       /* a place, in metres */
    const double x = at[0] - cam->at[0], y = at[1] - cam->at[1], z = at[2] - cam->at[2];
    return v3((float)(x * cam->right[0] + y * cam->right[1] + z * cam->right[2]), (float)(x * cam->down[0] + y * cam->down[1] + z * cam->down[2]),
              (float)(x * cam->ahead[0] + y * cam->ahead[1] + z * cam->ahead[2]));
}

typedef struct { vec at, n; float s, t; } spot;
static float near_;             /* game units: nothing closer has a place in the depth buffer */

static u32 put(ps2_wreck_corner *out, u32 n, u32 most, const spot q[3], u32 code) {
    spot in[4];
    u32 i, k, many = 0;
    for (i = 0; i < 3u; i++) {
        const spot *a = &q[i], *b = &q[(i + 1u) % 3u];
        if (a->at.z >= near_) in[many++] = *a;
        if ((a->at.z >= near_) != (b->at.z >= near_)) {
            float f = (near_ - a->at.z) / (b->at.z - a->at.z);
            in[many].at = add(a->at, mul(sub(b->at, a->at), f));
            in[many].n = add(a->n, mul(sub(b->n, a->n), f));
            in[many].s = mixf(a->s, b->s, f);
            in[many++].t = mixf(a->t, b->t, f);
        }
    }
    for (i = 2; i < many && n + 3u <= most; i++) for (k = 0; k < 3u; k++) {
        const spot *a = &in[k ? i - 2u + k : 0];
        ps2_wreck_corner *o = &out[n++];
        o->at[0] = a->at.x; o->at[1] = a->at.y; o->at[2] = a->at.z;
        o->normal[0] = a->n.x; o->normal[1] = a->n.y; o->normal[2] = a->n.z;
        o->s = a->s;
        o->t = a->t;
        o->code = code;
    }
    return n;
}

/* The eye is still where the pilot's was: the game needs a moment to leave the seat of an aircraft that is shot down. */
static int in_seat(const wreck *w, const ps2_cloud_camera *cam) {
    const piece *b = &w->pieces[0];
    const vec at = into(&b->turn, v3((float)(cam->at[0] - w->home[0] - b->at[0]), (float)(cam->at[1] - w->home[1] - b->at[1]), (float)(cam->at[2] - w->home[2] - b->at[2])));
    return w->mine && at.z > 0.0f && at.z < 0.5f * w->length + 5.0f && fabsf(at.x) < 3.0f && fabsf(at.y) < 5.0f;
}

u32 ps2_wreck_solid(const ps2_cloud_camera *cam, ps2_wreck_corner *out, u32 most, ps2_wreck_group *group, u32 *groups, ps2_wreck_uniform *u) {
    u32 n = 0, i, j, k, g = 0;
    memset(u, 0, sizeof *u);
    u->lens[0] = (float)(1.0 / cam->fx);
    u->lens[1] = (float)(1.0 / cam->fy);
    u->lens[2] = (float)cam->cx;
    u->lens[3] = (float)cam->cy;
    near_ = (float)fmax(1.08 * cam->depth[0], 1.0);
    for (i = 0; i < PS2_WRECK_MOST; i++) {
        const wreck *w = &wrecks[i];
        to_view view[PS2_WRECK_PIECES];
        vec turned[PS2_WRECK_PIECES][3];
        u8 paints[PS2_WRECK_PAINTS] = {0}, there[PS2_WRECK_PIECES] = {0}, any = 0;
        double at[3];
        if (!w->used || w->waiting || in_seat(w, cam)) continue;
        for (j = 0; j < w->npieces; j++) {
            const piece *p = &w->pieces[j];
            float (*to)[4] = u->piece[i * PS2_WRECK_PIECES + j];
            float *state = u->state[i * PS2_WRECK_PIECES + j];
            const vec *axis = &p->turn.x;
            vec here;
            if (!p->free || p->gone) continue;
            for (k = 0; k < 3u; k++) at[k] = w->home[k] + p->at[k];
            here = seen_at(cam, at);
            for (k = 0; k < 3u; k++) {
                turned[j][k] = seen(cam, axis[k]);
                to[k][0] = turned[j][k].x / (float)UNITS;
                to[k][1] = turned[j][k].y / (float)UNITS;
                to[k][2] = turned[j][k].z / (float)UNITS;
                to[k][3] = ((const float *)&p->middle)[k] - dot(turned[j][k], here);
            }
            for (k = 0; k < 3u; k++) {
                const vec *q = turned[j];
                view[j].m[k][0] = ((const float *)&q[0])[k] * (float)UNITS;
                view[j].m[k][1] = ((const float *)&q[1])[k] * (float)UNITS;
                view[j].m[k][2] = ((const float *)&q[2])[k] * (float)UNITS;
                view[j].m[k][3] = ((const float *)&here)[k] * (float)UNITS
                                - (view[j].m[k][0] * p->middle.x + view[j].m[k][1] * p->middle.y + view[j].m[k][2] * p->middle.z);
            }
            state[0] = w->age;
            state[1] = p->soot;
            state[2] = (float)(w->number % 97u) + 0.173f * j;
            state[3] = w->glow;
            {   float round_ = p->round + 1.0f, far = here.z, wide = (float)(256.0 / cam->fx), tall = (float)(224.0 / cam->fy);
                there[j] = far > -round_ && fabsf(here.x) < wide * (far + round_) + 1.6f * round_ && fabsf(here.y) < tall * (far + round_) + 1.6f * round_;
                any |= there[j];
            }
        }
        for (j = 0; j < w->ncuts; j++) {
            const cut *c = &w->cuts[j];
            float (*to)[4] = u->cut[i * PS2_WRECK_CUTS + j];
            to[0][0] = c->n.x; to[0][1] = c->n.y; to[0][2] = c->n.z; to[0][3] = c->d;
            to[1][0] = c->u.x; to[1][1] = c->u.y; to[1][2] = c->u.z; to[1][3] = c->size;
            to[2][0] = c->mid;
            to[2][1] = c->seed;
            to[2][2] = c->done ? expf(-(w->age - c->open) / 2.4f) : -1.0f;
        }
        for (j = 0; j < w->nholes; j++) {
            float *to = u->hole[i * PS2_WRECK_HOLES + j];
            to[0] = w->holes[j].at.x; to[1] = w->holes[j].at.y; to[2] = w->holes[j].at.z; to[3] = w->holes[j].r;
        }
        for (j = 0; j < w->m.tris; j++) paints[w->m.paint[j]] = 1;
        for (k = 0; k < PS2_WRECK_PAINTS; k++) {
            u32 first = n;
            int lead;
            if (!paints[k] || g >= PS2_WRECK_MOST * 4u) continue;
            for (lead = 1, j = 0; j < k; j++) if (paints[j]) lead = 0;      /* what has no paint goes with the first */
#define SEE(p, v) (vec){ view[p].m[0][0] * (v).x + view[p].m[0][1] * (v).y + view[p].m[0][2] * (v).z + view[p].m[0][3], \
                         view[p].m[1][0] * (v).x + view[p].m[1][1] * (v).y + view[p].m[1][2] * (v).z + view[p].m[1][3], \
                         view[p].m[2][0] * (v).x + view[p].m[2][1] * (v).y + view[p].m[2][2] * (v).z + view[p].m[2][3] }
#define FACE(p, v) add(add(mul(turned[p][0], (v).x), mul(turned[p][1], (v).y)), mul(turned[p][2], (v).z))
            for (j = 0; any && j < w->nbits; j++) {
                const bit *b = &w->bits[j];
                const corner *q = w->m.c[b->tri];
                const u32 p = root_of(w, b->piece);
                u32 code = i * PS2_WRECK_PIECES + p, c, kind = PS2_WRECK_SKIN, m = 0;
                vec face;
                spot s[3];
                if (w->m.paint[b->tri] != k || !there[p]) continue;
                for (c = 0; c < 2u; c++) if (b->cuts[c]) {
                    const u32 which = (b->cuts[c] - 1u) >> 1, side = (b->cuts[c] - 1u) & 1u;
                    if (w->cuts[which].done) code |= (i * PS2_WRECK_CUTS + which + 1u) << (6u + 7u * m) | side << (12u + 7u * m), m++;
                    else if (side) break;           /* still whole: the other one shows it */
                }
                if (c < 2u) continue;
                for (c = 0; c < 3u; c++) {
                    s[c].at = SEE(p, q[c].at);
                    s[c].n = FACE(p, q[c].n);
                    s[c].s = q[c].s;
                    s[c].t = q[c].t;
                }
                face = cross(sub(s[1].at, s[0].at), sub(s[2].at, s[0].at));
                if (dot(face, add(add(s[0].n, s[1].n), s[2].n)) < 0.0f) face = mul(face, -1.0f);
                if (dot(face, s[0].at) > 0.0f) {    /* seen from behind */
                    if (!w->m.sheet[b->tri]) kind = PS2_WRECK_INSIDE;
                    for (c = 0; c < 3u; c++) s[c].n = mul(s[c].n, -1.0f);
                }
                n = put(out, n, most, s, code | kind << 20 | (b->tri & 63u) << 23);
            }
            for (j = 0; lead && any && j < w->nextras; j++) {
                const extra *e = &w->extras[j];
                const u32 p = root_of(w, e->piece);
                spot s[3];
                vec face;
                u32 c;
                if (!w->cuts[e->cut].done || !there[p]) continue;
                for (c = 0; c < 3u; c++) { s[c].at = SEE(p, e->c[c]); s[c].n = FACE(p, e->n); s[c].s = s[c].t = 0.0f; }
                face = s[0].n;
                if (dot(face, s[0].at) > 0.0f) for (c = 0; c < 3u; c++) s[c].n = mul(s[c].n, -1.0f);
                n = put(out, n, most, s, (i * PS2_WRECK_PIECES + p) | (u32)e->kind << 20 | (u32)e->seed << 23);
            }
            for (j = 0; j < SHARDS; j++) {
                const shard *o = &w->shards[j];
                vec here, c0, face, q[6];
                u32 c;
                if (!o->used || (o->kind == PS2_WRECK_SHARD ? o->paint != k : !lead)) continue;
                for (c = 0; c < 3u; c++) at[c] = w->home[c] + o->at[c];
                here = seen_at(cam, at);
                if (here.z < -o->round || o->round * (float)cam->fy * 4.0f < 0.35f * here.z) continue;     /* less than a pixel */
                for (c = 0; c < o->corners; c++) q[c] = mul(add(here, seen(cam, out_of(&o->turn, o->c[c]))), (float)UNITS);
                face = seen(cam, out_of(&o->turn, o->n));
                c0 = q[0];
                {   const u32 kind = o->kind == PS2_WRECK_SHARD && dot(face, c0) > 0.0f ? PS2_WRECK_METAL : o->kind;
                    if (dot(face, c0) > 0.0f) face = mul(face, -1.0f);
                    for (c = 2; c < o->corners; c++) {
                        spot s[3];
                        s[0] = (spot){ q[0], face, o->st[0][0], o->st[0][1] };
                        s[1] = (spot){ q[c - 1u], face, o->st[c - 1u][0], o->st[c - 1u][1] };
                        s[2] = (spot){ q[c], face, o->st[c][0], o->st[c][1] };
                        n = put(out, n, most, s, i * PS2_WRECK_PIECES | kind << 20 | (u32)o->seed << 23);
                    }
                }
            }
#undef SEE
#undef FACE
            if (n > first) {
                group[g].first = first;
                group[g].count = n - first;
                group[g++].paint = k;
            }
        }
    }
    *groups = g;
    return n;
}

/* ---- smoke, fire, oil, sparks ---- */

static u32 put_puff(ps2_wreck_puff *out, u32 n, u32 most, vec a, vec b, float ra, float rb, float heat, float solid, float age, u32 seed, u32 kind) {
    ps2_wreck_puff *o;
    if (n >= most) return n;
    o = &out[n];
    o->a[0] = a.x; o->a[1] = a.y; o->a[2] = a.z;
    o->b[0] = b.x; o->b[1] = b.y; o->b[2] = b.z;
    o->ra = ra;
    o->rb = rb;
    o->heat = heat;
    o->solid = solid;
    o->age = age;
    o->seed = seed;
    o->kind = kind;
    return n + 1u;
}

/* Oil is thin: from far away it would be lost, so there it is drawn broader than it is. */
static float broader(float away) { return 1.0f + 1.7f * ease(35.0f, 140.0f, away) + 1.0f * ease(140.0f, 420.0f, away); }

/* The lines across the picture on which the links of a strand meet: halfway between the directions of both, and so
   long that both are as wide there. */
static void cord(const vec *p, u32 many, float across[][2]) {
    float x = 0.0f, y = 0.0f;           /* the direction of the link before */
    u32 i;
    for (i = 0; i < many; i++) {
        float ex = 0.0f, ey = 0.0f, c;
        if (i + 1u < many) {
            const float za = fmaxf(p[i].z, 0.3f), zb = fmaxf(p[i + 1u].z, 0.3f);
            float far;
            ex = p[i + 1u].x / zb - p[i].x / za;
            ey = p[i + 1u].y / zb - p[i].y / za;
            far = sqrtf(ex * ex + ey * ey);
            if (far > 1e-9f) ex /= far, ey /= far;
            else ex = x, ey = y;
        }
        c = 1.0f + x * ex + y * ey;
        across[i][0] = across[i][1] = 0.0f;
        if (i && i + 1u < many && c > 0.4f) {       /* or it turns back: two round ends */
            across[i][0] = -(y + ey) / c;
            across[i][1] = (x + ex) / c;
        }
        x = ex;
        y = ey;
    }
}

/* Something that glows, from a to b, as the lens sees it: right before it everything is out of focus, so it gets wider, and its light is
   spread over that. */
static u32 put_spark(ps2_wreck_puff *out, u32 n, u32 most, vec a, vec b, float ra, float rb, float heat, float solid, u32 seed) {
    const float lens = 0.02f * held(1.0f - 0.025f * (a.z + b.z), 0.0f, 1.0f), blur = lens / (0.5f * (ra + rb) + lens);
    return put_puff(out, n, most, a, b, 2.0f * ra + lens, 2.0f * rb + lens, heat, solid * powf(1.0f - blur, 1.5f), blur, seed, PS2_WRECK_SPARK);
}

/* What is left of a flame from a to b close to the eye: from inside it would be a flat colour with hard edges. */
static float clear_of_eye(vec a, vec b, float r) {
    const vec along = sub(b, a);
    const float far = dot(along, along);
    return ease(0.5f, 3.0f + r, size_of(more(a, along, far > 1e-6f ? held(-dot(a, along) / far, 0.0f, 1.0f) : 0.0f)));
}

static float middle_far(const ps2_wreck_puff *p) { return p->kind == PS2_WRECK_SMOKE ? p->a[2] : 0.5f * (p->a[2] + p->b[2]); }

u32 ps2_wreck_puffs(const ps2_cloud_camera *cam, double fine, ps2_wreck_puff *out, u32 most) {
    static ps2_wreck_puff list[16384];
    static float cord_far[16384];
    static u16 key[16384];
    static u32 order[2][16384];
    static struct { u32 of; float part; } hides[16384];         /* the wreck it is before, and how much of it is */
    vec to[PS2_WRECK_MOST];                                     /* where the wrecks are, how far away, and how much smoke is before them */
    float away[PS2_WRECK_MOST], before[PS2_WRECK_MOST];
    const float wide = (float)(256.0 / cam->fx), tall = (float)(224.0 / cam->fy);
    u32 i, j, n = 0, cords, many[256];
    int k;
#define IN_VIEW(p, r) ((p).z > -(r) + 0.3f && fabsf((p).x) < wide * ((p).z + (r)) + 1.6f * (r) && fabsf((p).y) < tall * ((p).z + (r)) + 1.6f * (r))
    if (most > 16384u) most = 16384u;
    for (j = 0; j < PS2_WRECK_MOST; j++) {
        const wreck *w = &wrecks[j];
        const double body[3] = { w->home[0] + w->pieces[0].at[0], w->home[1] + w->pieces[0].at[1], w->home[2] + w->pieces[0].at[2] };
        to[j] = seen_at(cam, body);
        away[j] = size_of(to[j]);
        to[j] = unit(to[j]);
        before[j] = 0.0f;
    }
    for (i = 0; i < PUFFS; i++) {
        const puff *p = &puffs[i];
        float r, spread, solid, heat, close, part = 0.0f, alone = 0.0f;       /* alone: how far the next one has gone */
        vec at, along;
        if (!p->used) continue;
        spread = 1.0f - expf(-p->age * p->slow);
        r = p->r0 + p->grow * (1.5f * (1.0f - expf(-p->age / p->quick)) + p->widen * p->age);
        at = seen_at(cam, p->at);
        if (p->burst) at = more(at, seen(cam, p->out), 1.0f - expf(-p->age / p->quick));
        if (!IN_VIEW(at, r + 4.0f + (p->made ? size_of(p->aside) : 0.0f))) continue;
        if (p->trail && p->whose && !p->brief) alone = ease(0.45f * BRIEF, BRIEF, p->age);
        along = seen(cam, mul(more(p->aside, p->along, spread), 1.0f + 0.5f * alone));
        {   float far = size_of(along);             /* never shorter than it is wide; a flame is drawn out from the beginning */
            const float half = far * 0.62f + r + p->tongue * expf(-p->age / 0.25f);
            along = far > 1e-4f ? mul(along, half / far) : v3(0, 0, r);
            if (p->trail)               /* it ends where the tear is, or where that was when the next one came: nothing of it is ahead of the piece */
                at = more(at, along, fminf(r + size_of(p->aside) / 1.2f * held(p->age / p->next, 0.0f, 1.0f), half) / half - 1.0f);
        }
        heat = p->burst ? expf(-powf(p->age / p->cool, 1.5f)) * mixf(0.48f, 1.0f, ease(0.0f, 0.30f, p->age)) * mixf(0.5f, 1.0f, ease(p->life, 0.45f * p->life, p->age)) : expf(-p->age / fmaxf(p->cool, 0.01f));     /* an explosion is hottest when all of its fuel has caught fire */
        /* what a trail is made of is spread out as it widens, so ever more light comes through */
        solid = p->solid * (p->trail ? 0.75f * p->grow / fmaxf(r, 0.75f * p->grow) : powf(1.25f * p->grow / fmaxf(r, 1.25f * p->grow), 1.35f)) * ease(p->life, 0.45f * p->life, p->age);
        solid *= 1.0f + alone;
        if (p->late) {
            const float full = p->r0 + 1.5f * p->grow;
            heat = expf(-powf(p->age / p->cool, 3.2f)) * mixf(0.48f, 1.0f, ease(0.0f, 0.30f, p->age));
            solid = p->solid * powf(full / fmaxf(r, full), 1.3f) * ease(p->life, 0.5f * p->life, p->age);
        }
        if (p->made) {
            const float full = p->r0 + 1.5f * p->grow;
            heat = p->made == EARTH ? p->earth : 0.0f;
            solid = p->solid * powf(full / fmaxf(r, full), 1.7f) * ease(p->life, 0.45f * p->life, p->age);
        }
        /* who flies behind it looks along its trail, and would see little else */
        if (p->trail && dot(along, at) > 0.0f) solid *= mixf(0.10f, 1.0f, ease(0.12f, 0.55f, size_of(cross(unit(along), unit(at)))));
        close = ease(0.5f, 3.0f + r, at.z);
        if (solid * close < 0.004f) continue;
        for (j = 0; j < PS2_WRECK_MOST && !(p->trail && wrecks[j].used && wrecks[j].order == p->whose); j++) ;
        if (j < PS2_WRECK_MOST) {       /* how near it comes to the line of sight to its wreck, and how far before that */
            const vec a = more(at, to[j], -dot(at, to[j])), b = more(along, to[j], -dot(along, to[j]));
            const float s = held(-dot(a, b) / fmaxf(dot(b, b), 1e-6f), -1.0f, 1.0f), off = size_of(more(a, b, s)) / r;
            part = ease(4.0f, 25.0f, away[j] - dot(more(at, along, s), to[j]));
            before[j] += 2.5f * solid * close * part * powf(fmaxf(1.0f - off * off, 0.0f), 3.0f);
            part *= ease(1.3f, 0.5f, off);
        }
        if (n < most) hides[n].of = j, hides[n].part = part;
        n = put_puff(list, n, most, at, along, r, r, heat, solid * close, p->age, p->seed | (u32)(p->trail | p->lit) << 24 | MADE(p->made), PS2_WRECK_SMOKE);
    }
    for (i = 0; i < n; i++) if (hides[i].part > 0.0f && before[hides[i].of] > 0.35f)       /* a wreck stays in sight behind its own trail */
        list[i].solid *= mixf(1.0f, 0.35f / before[hides[i].of], hides[i].part);
    for (i = 0; i < DROPS; i++) {
        const drop *p = &drops[i];
        const int water = p->seed >> 25 & 3u;       /* oil shows as drops, water as streaks of spray */
        vec at, v;
        float r;
        if (!p->used) continue;
        at = seen_at(cam, p->at);
        r = p->r * ease(p->life, 0.6f * p->life, p->age) * (p->ran ? broader(at.z) : 1.0f);
        if (!IN_VIEW(at, 1.0f) || r * fine < 0.10f * at.z) continue;
        v = seen(cam, water ? p->speed : v3(p->speed.x - (float)me->speed[0], p->speed.y - (float)me->speed[1], p->speed.z - (float)me->speed[2]));
        v = mul(v, water ? -1.0f / 50.0f : -1.0f / 1100.0f);
        if (p->ran) v = more(v, seen(cam, unit(p->speed)), -2.4f * r * expf(-p->age / 0.35f));      /* what has just torn off is drawn out */
        n = put_puff(list, n, most, at, add(at, v), r, r, 0.0f, 1.0f, p->age, p->seed | 1u, PS2_WRECK_OIL);
    }
    for (i = 0; i < SPARKS; i++) {
        const spark *p = &sparks[i];
        vec at, v, tip;
        float left;
        if (!p->used) continue;
        at = seen_at(cam, p->at);
        if (!IN_VIEW(at, 3.0f)) continue;
        left = 1.0f - p->age / p->life;
        v = seen(cam, v3(p->speed.x - 0.75f * (float)me->speed[0], p->speed.y - 0.75f * (float)me->speed[1], p->speed.z - 0.75f * (float)me->speed[2]));
        tip = more(at, v, -1.0f / (55.0f + 16.0f * size_of(v) / fmaxf(at.z, 0.3f)));       /* right before the eye it stays a spark, or it would be a glowing beam */
        n = put_spark(list, n, most, at, tip, fminf(p->r, 0.003f * fmaxf(at.z, 0.3f)), fminf(p->r, 0.003f * fmaxf(tip.z, 0.3f)),
                      0.25f + 0.75f * left, fminf(4.0f * left, 1.0f) * ease(0.7f, 1.6f, fminf(at.z, tip.z)), i);
    }
    for (i = 0; i < BRANDS; i++) if (brands[i].used) {      /* it glows, and a flame streams back along its trail */
        const brand *p = &brands[i];
        const vec at = seen_at(cam, p->at), v = seen(cam, p->speed), root = more(at, unit(v), 1.5f * p->r), tip = more(at, v, -(12.0f * p->r + 0.6f) / fmaxf(size_of(v), 1.0f));
        const float left = ease(0.0f, 0.35f, 1.0f - p->age / p->life);
        if (!IN_VIEW(at, 5.0f)) continue;
        n = put_spark(list, n, most, at, more(at, v, -0.01f), 0.45f * p->r, 0.45f * p->r, 0.85f, left * ease(1.0f, 6.0f, at.z), i);
        n = put_puff(list, n, most, root, tip, 2.6f * p->r, 2.6f * p->r, 1.0f, left * clear_of_eye(root, tip, p->r), p->age, 37u * i + 5u, PS2_WRECK_FLAME);
    }
    for (i = 0; i < FLASHES; i++) if (flashes[i].used) {
        const flash *p = &flashes[i];
        const vec at = seen_at(cam, p->at);
        const float r = p->size * 46.0f * (1.0f - 0.6f * expf(-p->age / 0.05f)), left = 1.0f - ease(0.13f, 0.38f, p->age);
        u32 s = p->seed;
        if (!IN_VIEW(at, r)) continue;
        n = put_puff(list, n, most, at, at, r, r, expf(-p->age / 0.16f), 1.0f, p->age, i, PS2_WRECK_LIGHT);
        for (j = 0; left > 0.0f && j < 18u; j++) {      /* flames shoot out on all sides */
            const vec way = seen(cam, way_out(p->lies ? &p->up : NULL, &s));
            const float far = p->size * from_to(&s, 15.0f, 27.0f) * (1.0f - expf(-p->age / 0.045f)), thick = p->size * from_to(&s, 3.2f, 5.4f);
            const vec a = more(at, way, 0.2f * far), b = more(at, way, far);
            n = put_puff(list, n, most, a, b, thick, thick, 2.0f, left * clear_of_eye(a, b, thick), p->age, (u32)(rnd(&s) * 1023.0f), PS2_WRECK_FLAME);
        }
    }
    for (i = 0; i < JETS; i++) {
        const jet *p = &jets[i];
        const float gone = p->age / p->life, tip = p->far * (1.0f - expf(-p->age / 0.12f));
        vec at, way;
        if (!p->used) continue;
        at = seen_at(cam, p->at);
        if (!IN_VIEW(at, p->far * 1.3f)) continue;
        way = more(p->way, v3(0, 0, -1.0f), 4.9f * p->age * p->age / p->far);
        way = seen(cam, way);
        /* it leaves the middle, gets broader and falls apart from its tip */
        n = put_puff(list, n, most, more(at, way, tip * 0.55f * ease(0.05f, 0.9f, gone)), more(at, way, tip), p->r * (0.55f + 0.6f * gone), p->r * (0.55f + 0.6f * gone),
                     gone, 1.0f - ease(0.72f, 1.0f, gone), p->made == EARTH ? p->earth : p->age, p->seed | (u32)p->lit << 24 | MADE(p->made), PS2_WRECK_SPIKE);
    }
    for (i = 0; i < PS2_WRECK_MOST; i++) for (j = 0; wrecks[i].used && j < wrecks[i].ncuts; j++) {      /* flames that lick along the tears */
        const wreck *w = &wrecks[i];
        const cut *c = &w->cuts[j];
        const float since = w->age - c->open;
        u32 m;
        if (!c->ok || !c->done || !c->rims) continue;
        for (m = 0; m < 10u; m++) {
            const int stump = m < 8u;
            const float left = held((burns(w, c, stump) - since) / 1.5f, 0.0f, 1.0f), g = w->grown * sqrtf(c->fire);
            u32 r = stump ? c->rims * (2u * m + 1u) / 16u : c->rims * (1u + 2u * (m & 1u)) / 4u;
            const piece *p = holder(w, c, &r, stump);
            const float beat = 7.0f * w->age + 3.7f * m, f = beat - floorf(beat), now = mixf(lot((int)beat, (int)(m + 9u * j)), lot((int)beat + 1, (int)(m + 9u * j)), f * f * (3.0f - 2.0f * f));
            const float far = (stump ? 1.6f + 3.4f * now : 0.7f + 1.1f * now) * g * mixf(0.4f, 1.0f, left) * ease(0.0f, 0.15f, since + 0.03f);
            const float round_ = (stump ? 0.42f + 0.38f * lot((int)m, (int)j) : 0.24f) * g;
            double root[3];
            vec a, b, way;
            if (!p || left <= 0.0f || (stump && m % 2u && c->fire < 1.0f)) continue;
            world_at(w, p, edge_of(c, r, stump, 0.15f * c->size), root);
            for (k = 0; k < 3; k++) root[k] += w->home[k];
            a = seen_at(cam, root);
            if (!IN_VIEW(a, far + 1.0f)) continue;
            way = unit(p->speed);
            way = more(way, v3(lot((int)beat, 71 + (int)m) - 0.5f, lot((int)beat, 95 + (int)m) - 0.5f, -0.35f), 0.10f);
            b = more(a, seen(cam, way), -far);
            n = put_puff(list, n, most, a, b, round_, round_, left, ease(0.5f, 3.0f, a.z), w->age, m + 16u * j + 131u * (w->number & 7u), PS2_WRECK_FLAME);
        }
    }
    cords = n;
    for (i = 0; i < STRANDS; i++) if (strands[i].used && strands[i].beads) {
        const strand *t = &strands[i];
        const wreck *w = &wrecks[t->wreck];
        const piece *p = &w->pieces[root_of(w, t->piece)];
        const int comes = t->on && t->age < t->flow && w->used && !p->gone;
        vec q[BEADS + 1];
        float r[BEADS + 1], old[BEADS + 1];
        u32 own[BEADS + 1], all = 0, a, b;          /* own: a number for each bead */
        if (comes) {                                /* it has a foot */
            double root[3];
            world_at(w, p, t->root, root);
            for (k = 0; k < 3; k++) root[k] += w->home[k];
            q[0] = seen_at(cam, root);
            r[0] = 1.3f * t->r;
            old[0] = 0.0f;
            own[0] = (u32)(t->age / TICK + 1.5f);
            all = 1;
        }
        for (j = 0; j < t->beads; j++, all++) {
            const bead *d = &t->b[(t->head + BEADS - j) % BEADS];
            q[all] = seen_at(cam, d->at);
            old[all] = t->age - d->born;
            r[all] = thick_at(d, old[all]);
            own[all] = (u32)(d->born / TICK + 0.5f);
        }
        for (a = 0; a < all; a = b) {               /* each piece that holds together is one cord */
            vec u[BEADS + 3], c[4 * (BEADS + 3)], mid;
            float h[BEADS + 3], thick[4 * (BEADS + 3)], across[4 * (BEADS + 3)][2], far = 0.0f, near, draws, wider;
            u32 is[BEADS + 3], links = 0, first = n, parts, m;
            for (; a < all && r[a] <= 0.0f; a++) {}
            for (b = a; b < all && r[b] > 0.0f; b++) {}
            if (a == b) break;
            mid = mul(add(q[(a + b - 1u) / 2u], q[(a + b) / 2u]), 0.5f);
            draws = a || !comes ? ease(0.25f, 0.60f, old[(a + b) / 2u]) : 0.0f;     /* it draws together, the longer the more */
            wider = broader(mid.z);
            if (b == a + 1u && (a || !comes)) {     /* that is as good as a drop */
                const vec by = mul(sub(q[a ? a - 1u : 0u], q[b < all ? b : a]), (a && b < all ? 0.35f : 0.7f) * (1.0f - 0.4f * draws));
                if (!IN_VIEW(mid, 1.0f) || r[a] * wider * fine < 0.10f * mid.z) continue;
                n = put_puff(list, n, most, more(mid, by, 0.5f), more(mid, by, -0.5f), r[a] * wider, r[a] * wider, 0.0f, 1.0f, old[a], ((own[a] * 7u + i) << 1 & 1023u) | 1u, PS2_WRECK_OIL);
                if (n > first) cord_far[first] = middle_far(&list[first]);
                continue;
            }
            if (a || !comes) {                      /* both ends run out to a point */
                u[links] = a ? mul(add(q[a - 1u], q[a]), 0.5f) : more(q[0], sub(q[0], q[1]), 0.5f);
                is[links] = 0;
                h[links++] = 0.0f;
            }
            for (j = a; j < b; j++) {
                u[links] = q[j];
                is[links] = own[j];
                h[links++] = r[j] * wider * (1.0f + 0.15f * draws);
            }
            u[links] = b < all ? mul(add(q[b - 1u], q[b]), 0.5f) : b > 1u ? more(q[b - 1u], sub(q[b - 1u], q[b - 2u]), 0.5f) : q[b - 1u];
            is[links] = own[b - 1u] + 7u;
            h[links++] = 0.0f;
            for (j = 0; j < links; j++) u[j] = more(mid, sub(u[j], mid), 1.0f - 0.4f * draws);
            for (j = m = 1; j < links; j++) {       /* where it lies in a heap one is enough for its width */
                const float za = fmaxf(u[m - 1u].z, 0.3f), zb = fmaxf(u[j].z, 0.3f), x = u[j].x / zb - u[m - 1u].x / za, y = u[j].y / zb - u[m - 1u].y / za,
                            broad = fmaxf(h[j], h[m - 1u]) / fminf(za, zb);
                if (j + 1u < links && h[j] > 0.0f && x * x + y * y < 0.5f * broad * broad) continue;
                u[m] = u[j];
                is[m] = is[j];
                h[m++] = h[j];
            }
            links = m;
            {   const vec *e = &u[links - 1u];      /* how long a link is in the picture */
                const float za = fmaxf(u[0].z, 1.0f), zb = fmaxf(e->z, 1.0f), x = e->x / zb - u[0].x / za, y = e->y / zb - u[0].y / za;
                near = sqrtf(x * x + y * y) * (float)fine / (float)(links - 1u);
            }
            parts = near > 32.0f ? 4u : near > 16.0f ? 3u : near > 6.0f ? 2u : 1u;
            for (j = m = 0; j < links; j++) {       /* near enough to see it, all of it is a curve, and nowhere quite as thick as beside it */
                u32 g;
                for (g = 1; j && g < parts; g++) {
                    const float f = (float)g / parts, ff = f * f, fff = ff * f;
                    const u32 j0 = j > 1u ? j - 2u : 0u, j3 = j + 1u < links ? j + 1u : j;
                    const float f0 = -0.5f * f + ff - 0.5f * fff, f1 = 1.0f - 2.5f * ff + 1.5f * fff, f2 = 0.5f * f + 2.0f * ff - 1.5f * fff, f3 = -0.5f * ff + 0.5f * fff;
                    c[m] = add(add(mul(u[j0], f0), mul(u[j - 1u], f1)), add(mul(u[j], f2), mul(u[j3], f3)));
                    thick[m] = fmaxf(h[j0] * f0 + h[j - 1u] * f1 + h[j] * f2 + h[j3] * f3, 0.0f);
                    thick[m] *= 1.0f + (0.8f * powf(lot((int)(is[j] * 12u + g * 12u / parts), (int)i), 3.0f) - 0.2f) * fminf(size_of(sub(c[m], c[m - 1u])) / (6.0f * thick[m] + 1e-6f), 1.0f);
                    m++;
                }
                c[m] = u[j];
                thick[m++] = h[j];
            }
            cord(c, m, across);
            for (j = 0; j + 1u < m; j++) {
                u32 last_;
                if ((thick[j] <= 0.0f && thick[j + 1u] <= 0.0f) || !IN_VIEW(c[j], 3.0f) || t->r * fine < 0.2f * c[j].z) continue;
                memcpy(&last_, &across[j + 1u][1], sizeof last_);
                n = put_puff(list, n, most, c[j], c[j + 1u], thick[j], thick[j + 1u], across[j][0], across[j][1], across[j + 1u][0], last_, PS2_WRECK_STRAND);
            }
            for (j = first; j < n; j++) far += middle_far(&list[j]) / (float)(n - first);
            for (j = first; j < n; j++) cord_far[j] = far;      /* all of it before or behind a flame, or it would look cut */
        }
    }
    /* the furthest first */
    for (i = 0; i < n; i++) {
        float far = i < cords ? middle_far(&list[i]) : cord_far[i];
        key[i] = (u16)(65535.0f - held(logf(fmaxf(far, 0.05f) / 0.05f) * 4600.0f, 0.0f, 65535.0f));
        order[0][i] = i;
    }
    for (k = 0; k < 2; k++) {
        const u32 *from = order[k], sh = (u32)k * 8u;
        u32 *to = order[k ^ 1], sum = 0;
        memset(many, 0, sizeof many);
        for (i = 0; i < n; i++) many[key[from[i]] >> sh & 255u]++;
        for (i = 0; i < 256u; i++) { u32 c = many[i]; many[i] = sum; sum += c; }
        for (i = 0; i < n; i++) to[many[key[from[i]] >> sh & 255u]++] = from[i];
    }
    for (i = 0; i < n; i++) out[i] = list[order[0][i]];
    return n;
}

void ps2_wreck_marks(const ps2_cloud_camera *cam, ps2_wreck_foam *f) {
    u32 i, n = 0;
    memset(f, 0, sizeof *f);
    for (i = 0; i < SITES && n < PS2_WRECK_MARKS; i++) if (sites[i].used && sites[i].water && sites[i].at[2] < 2.0) {      /* the sea; a lake has none */
        const site *o = &sites[i];
        float *m = f->mark[n++];
        m[0] = (float)(o->at[0] - cam->at[0]);
        m[1] = (float)(o->at[1] - cam->at[1]);
        m[2] = powf(o->size, 0.75f) * (o->body ? 31.0f : 23.0f) * (1.0f - 0.8f * expf(-o->age / 0.75f));
        m[3] = (float)(o->seed & 63u) + 0.99f * ease(o->life, 0.38f * o->life, o->age);
    }
}

int ps2_wreck_heard(const ps2_cloud_camera *cam, float *metres, float *side, float *size, int *water) {
    u32 i;
    for (i = 0; i < THUDS; i++) {
        thud *t = &thuds[i];
        double far = 0.0, right = 0.0;
        int k;
        if (!t->used) continue;
        for (k = 0; k < 3; k++) {
            const double v = t->at[k] - cam->at[k];
            far += v * v;
            right += v * cam->right[k];
        }
        far = sqrt(far);
        if (far > SOUND * t->age) continue;
        t->used = 0;
        *metres = (float)far;
        *side = (float)(right / fmax(far, 1.0));
        *size = t->size;
        *water = t->water;
        return 1;
    }
    return 0;
}

void ps2_wreck_oil(float oil[3]) {
    oil[0] = me->splash.much;
    oil[1] = me->splash.age;
    oil[2] = (float)me->splash.number;
}
