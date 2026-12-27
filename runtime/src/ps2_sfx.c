#include "ps2_sfx.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define RATE 48000.0f
#define TAU  6.28318531f
#define MOST 512u
/* How loud the own engine is, as it is heard, with the throttle closed, and what full power adds.
   The game's music and radio are at 0.05 to 0.13: any less and nothing is left of the engine. */
#define COAST 0.030f
#define THRUST 0.050f
#define ENGINE_MOST 3.0f        /* a voice the game fades out is not made louder than this */
#define BESIDE 0.17f            /* the engines of the others; the game plays ten at once in formation */
#define BESIDE_PROP 0.50f
#define STRIKE 2.3f             /* bullets on a target, against what the game asks */
#define ASIDE 0.25f             /* the share of the engine that makes room for the cannon at full power */
#define UNIT (4.0f / 32768.0f)  /* the files hold a quarter of the loudness, to leave room for peaks */

static float clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
/* share of the way to go in n frames, to be nearly there after `seconds` */
static float pace(float seconds, u32 n) { return 1.0f - expf(-(float)n / (seconds * RATE)); }
static u32 seed = 0x2545F491u;
static float unit(void) {       /* 0..1 */
    seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
    return (float)(seed >> 8) * (1.0f / 16777216.0f);
}

/* ---- the recordings ------------------------------------------------------------------ */

typedef struct { const s16 *s; u32 frames; int channels; } record;
#define TAKES 6
static struct { record take[TAKES]; int takes, last; } book[SFX_ROLES];
static float heard[SFX_SEAT + 1];       /* how loud the engine's loops are, as they are heard */
static const char *const role_name[SFX_ROLES] = {
    "", "loop-idle", "loop-body", "loop-roar", "loop-burner", "loop-seat",
    "loop-near", "loop-whine", "loop-far", "loop-distant", "loop-prop", "loop-prop-near",
    "loop-gun", "loop-wind", "loop-cloud", "loop-rain", "loop-patter", "loop-shower", "loop-snow",
    "blast-", "blast-far-", "launch-", "pass-", "gun-start-", "gun-end", "burner-on", "boom", "hit-",
    "special-", "drop-", "bomb-", "bomb-sea-", "bomb-far-",
};
static volatile int ready;

int ps2_sfx_give(const char *name, const s16 *samples, u32 frames, int channels) {
    int i, best = 0;
    size_t most = 0;
    if (ready || !samples || frames < 1000u || channels < 1 || channels > 2) return 0;
    for (i = 1; i < SFX_ROLES; i++) {   /* the longest name that fits: blast-far- before blast- */
        size_t n = strlen(role_name[i]);
        if (n > most && !strncmp(name, role_name[i], n)
            && (role_name[i][n - 1] == '-' || !name[n])) { most = n; best = i; }
    }
    if (!best || book[best].takes >= (best <= SFX_LOOPS ? 1 : TAKES)) return 0;
    book[best].take[book[best].takes++] = (record){ samples, frames, channels };
    return best;
}

/* The loudness of a loop without its deep bass, which hardly counts: two high passes at 200 Hz. */
static float loudness(const record *r) {
    float g = 1.0f - TAU * 200.0f / RATE, in = 0.0f, mid = 0.0f, out = 0.0f;
    double sum = 0.0;
    u32 i, w = (u32)r->channels;
    for (i = 0; i < r->frames; i++) {
        float x = r->s[i * w] * UNIT, y = g * (mid + x - in);
        in = x;
        out = g * (out + y - mid);
        mid = y;
        sum += (double)out * out;
    }
    return (float)sqrt(sum / r->frames);
}

/* The game mixes its voices to fit each other: replace all of them or none. */
void ps2_sfx_ready(void) {
    int i, all = 1;
    for (i = 1; i < SFX_ROLES; i++) if (!book[i].takes) {
        ps2_log("sound: recording %s is missing, the game's own effects stay", role_name[i]);
        all = 0;
    }
    if (!all) return;
    for (i = SFX_IDLE; i <= SFX_SEAT; i++) heard[i] = loudness(&book[i].take[0]);
    ready = 1;
}

/* One of its takes, never the same twice running. */
static const record *any_take(int role) {
    int n = book[role].takes, take = (int)(unit() * (float)(n - (n > 1)));
    if (n > 1 && take >= book[role].last) take++;
    book[role].last = take;
    return &book[role].take[take];
}

/* between four neighbours; one: how far apart the values of a channel are */
static float between(const s16 *p, long a, long b, long c, long d, float t) {
    float w = p[a], x = p[b], y = p[c], z = p[d];
    float k1 = 0.5f * (y - w), k2 = w - 2.5f * x + 2.0f * y - 0.5f * z, k3 = 0.5f * (z - w) + 1.5f * (x - y);
    return ((k3 * t + k2) * t + k1) * t + x;
}

static float loop_at(const record *r, double at, int c) {
    long n = (long)r->frames, i = (long)at, s = r->channels;
    long b = i + 1 < n ? i + 1 : i + 1 - n, d = i + 2 < n ? i + 2 : i + 2 - n;
    return between(r->s + (s == 2 ? c : 0), (i ? i - 1 : n - 1) * s, i * s, b * s, d * s, (float)(at - (double)i));
}

/* ---- which recording stands in for which waveform -------------------------------------- */

/* The waveforms of SLUS-20152, named by their first 256 bytes, and the pitch at which the
   recording plays as it was recorded. */
#define BLAST_AWAY 0xB6D343B3u  /* an aircraft explodes more than 800 m away */
#define DRY_ROAR 0x797B4B54u    /* full power; aircraft without an afterburner have it in place of one */
static const struct { u32 wave; s16 role; u16 pitch; } stand_in[] = {
    { 0xB8004F78u, SFX_IDLE, 1881 }, { 0x894C83B2u, SFX_BODY, 1881 },
    { DRY_ROAR, SFX_ROAR, 1881 }, { 0x1B757851u, SFX_BURNER, 1881 },
    { 0xA9BC7321u, SFX_SEAT, 1881 },
    { 0xD0BD2F60u, SFX_NEAR, 665 }, { 0x2114EB11u, SFX_WHINE, 740 },
    { 0xE0F6781Cu, SFX_FAR, 920 }, { 0xC8E0E4B3u, SFX_FAR, 700 }, { 0xA143F7D8u, SFX_DISTANT, 1000 },
    { 0xE67D36DFu, SFX_PROP, 730 }, { 0xD60D9C59u, SFX_PROP_NEAR, 1130 },
    { 0x28F2CEDEu, SFX_GUN, 1881 },
    { 0xAA93399Cu, SFX_BLAST, 750 }, { BLAST_AWAY, SFX_BLAST, 750 }, { 0x215E516Au, SFX_LAUNCH, 4224 }, { 0xA0E4F019u, SFX_LAUNCH, 1493 },
    { 0x8CD72039u, SFX_PASS, 828 },
    { 0xDEFEA05Cu, SFX_HIT, 1230 },
    { 0x523AABF3u, SFX_SPECIAL, 860 }, { 0xE5339EA4u, SFX_DROP, 383 }, { 0x1E7355FBu, SFX_DROP, 383 },
    { 0x325BFF2Cu, SFX_BOMB, 650 },     /* about a kilometre away */
    { 0x17E4387Fu, SFX_OVER, 407 },     /* a second layer for bombs within 200 m; the recordings have it */
};
/* The game numbers its sounds: a bank, and a tone in it.  Bank 0 is the menus', 10 has the effects
   of the flight, and each aircraft has one with its engine: loops 0 to 3, and 8 for what is
   heard of it in the cockpit.  A weapon has three tones, one for the view without a cockpit, one
   for the cockpit, one for outside.  The QAAM shares its waveforms with the standard missile. */
#define EFFECTS 10u
/* The game plays a bomb as loud as ever, however far away it goes off.  Its recording on land is of
   one close by: a crack that, two or three kilometres away and one after the other, is heard as a
   gun.  From CRACKS metres on another takes over, a dull thump; from THUMPS on it is alone, and
   grows quieter, by half at twice the way. */
#define CRACKS 1200.0f
#define THUMPS 1700.0f
#define QAAM(tone) ((tone) >= 29u && (tone) <= 31u)
#define STANDARD(tone) ((tone) >= 22u && (tone) <= 24u)
static float natural[48];       /* that pitch, for what each voice plays now */
static struct { u32 bank, tone, usual; int water; float metres; } about;

static int own_engine(int role) { return role >= SFX_IDLE && role <= SFX_SEAT; }

/* ---- what is going on, set by other threads -------------------------------------- */

static volatile float scene_speed, scene_load, scene_inside, scene_rain;
static volatile u32 scene_bangs;        /* times the speed of sound was passed */
static volatile int cloud_age, scene_snow, scene_pilot;
static struct { double at[3], v[3], seconds; float speed, load; int any, fast; } fly;

void ps2_sfx_fly(const double at[3], double seconds) {
    double dt = seconds - fly.seconds, v[3], speed = 0.0, load = 0.0, k;
    int i;
    if (++cloud_age > 30) scene_inside = scene_rain = 0.0f;
    if (fly.any && dt <= 0.0) return;
    for (i = 0; i < 3; i++) { v[i] = fly.any ? (at[i] - fly.at[i]) / dt : 0.0; speed += v[i] * v[i]; }
    speed = sqrt(speed);
    memcpy(fly.at, at, sizeof fly.at);
    fly.seconds = seconds;
    if (!fly.any || dt > 1.0 || !(speed < 1500.0)) { fly.any = 1; return; }    /* put somewhere else */
    k = 1.0 - exp(-dt / 0.15);
    for (i = 0; i < 3; i++) {
        double d = (v[i] - fly.v[i]) * k;
        fly.v[i] += d;
        load += (d / dt) * (d / dt);
    }
    fly.speed += ((float)speed - fly.speed) * (float)(1.0 - exp(-dt / 0.3));
    fly.load += (clamp((float)(sqrt(load) / 9.81), 0.0f, 12.0f) - fly.load) * (float)(1.0 - exp(-dt / 0.25));
    if (!fly.fast && fly.speed > 345.0f) { fly.fast = 1; scene_bangs++; }
    else if (fly.fast && fly.speed < 325.0f) fly.fast = 0;
    scene_speed = fly.speed;
    scene_load = fly.load;
}

void ps2_sfx_cloud(float inside, float rain, int snow, int pilot) {
    scene_inside = clamp(inside, 0.0f, 1.0f);
    scene_rain = clamp(rain, 0.0f, 1.0f);
    scene_snow = snow;
    scene_pilot = pilot;
    cloud_age = 0;
}

/* Wrecks that have come down, from the thread that draws to the one that mixes. */
#define CRASHES 8u
static struct { float size, metres, side; int water; } crashes[CRASHES];
static u32 crashes_in, crashes_out;

void ps2_sfx_crash(int water, float size, float metres, float side) {
    const u32 in = __atomic_load_n(&crashes_in, __ATOMIC_RELAXED);
    if (!ready || in - __atomic_load_n(&crashes_out, __ATOMIC_ACQUIRE) >= CRASHES) return;
    crashes[in % CRASHES].water = water;
    crashes[in % CRASHES].size = size;
    crashes[in % CRASHES].metres = metres;
    crashes[in % CRASHES].side = side;
    __atomic_store_n(&crashes_in, in + 1u, __ATOMIC_RELEASE);
}

/* ---- what plays once ------------------------------------------------------------------- */

#define SHOTS 24
typedef struct {
    const record *from;         /* NULL: free */
    double at, first;           /* where it is, and where it begins: it waits until it gets there */
    long end;                   /* and where it stops */
    float rate, weight, l, r, to_l, to_r;
    int role;
    int follows;                /* the voice that sets its loudness, -1 when it has ended */
} shot;
static shot shots[SHOTS];

static void let_go(u32 voice) {
    int i;
    for (i = 0; i < SHOTS; i++) if (shots[i].follows == (int)voice) shots[i].follows = -1;
}

static shot *fire(int role, u32 voice, float rate, float weight, double first, float l, float r) {
    int i, pick = 0;
    double most = -1.0;
    if (!book[role].takes || weight <= 0.0f) return NULL;
    for (i = 0; i < SHOTS; i++) {
        double done = shots[i].from ? shots[i].at / (double)shots[i].end : 2.0;
        if (done > most) { most = done; pick = i; }
    }
    /* two or three let go in the same moment are one salvo, not two or three times as loud */
    for (i = 0; i < SHOTS; i++)
        if (shots[i].from && shots[i].role == role && shots[i].first == first && fabs(shots[i].at - first) < 0.06 * RATE && (role == SFX_SPECIAL || role == SFX_LAUNCH || role == SFX_DROP)) weight *= 0.6f;
    shots[pick] = (shot){ any_take(role), first, first, 0, rate, weight, l, r, l, r, role, (int)voice };
    shots[pick].end = (long)shots[pick].from->frames;
    return &shots[pick];
}

/* A wreck comes down: an explosion, deeper and longer than one in the air, and over it what a bomb throws up there, on land near
   and far as above.  From CRACKS metres on it grows quieter, by half at twice the way. */
#define CRASH 0.95f
static void crash(void) {
    u32 out = crashes_out;
    for (; out != __atomic_load_n(&crashes_in, __ATOMIC_ACQUIRE); out++) {
        const float metres = crashes[out % CRASHES].metres, size = clamp(crashes[out % CRASHES].size, 0.5f, 3.0f), turn = 0.25f * TAU * 0.5f * (1.0f + 0.9f * clamp(crashes[out % CRASHES].side, -1.0f, 1.0f));
        const float loud = CRASH * powf(size, 0.3f) * fminf(CRACKS / fmaxf(metres, 1.0f), 1.0f), rate = powf(size, -0.12f) * (0.95f + 0.10f * unit());
        const float near = clamp((THUMPS - metres) / (THUMPS - CRACKS), 0.0f, 1.0f), far = sqrtf(1.0f - near * near), l = loud * cosf(turn), r = loud * sinf(turn);
        if (loud < 0.02f) continue;
        fire(SFX_BLAST_FAR, 99u, 0.68f * rate, 1.0f, 0.0, l, r);
        if (crashes[out % CRASHES].water) fire(SFX_BOMB_SEA, 99u, 0.72f * rate, 0.8f, 0.0, l, r);
        else {
            fire(SFX_BOMB_FAR, 99u, 0.85f * rate, 0.8f * far, 0.0, l, r);
            fire(SFX_BOMB, 99u, 0.85f * rate, 0.8f * near, 0.0, l, r);
        }
    }
    __atomic_store_n(&crashes_out, out, __ATOMIC_RELEASE);
}

/* ---- the mix ------------------------------------------------------------------------------ */

typedef struct { float a, b; } filter;     /* two-pole low pass */
static float run(filter *f, float in, float g) {       /* g: tan(pi hz / rate) */
    float a1 = 1.0f / (1.0f + g * (g + 1.41421356f)), v3 = in - f->b;
    float v1 = a1 * (f->a + g * v3), v2 = f->b + g * v1;
    f->a = 2.0f * v1 - f->a; f->b = 2.0f * v2 - f->b;
    return v2;
}
static float bend(float hz) { return tanf(0.5f * TAU * clamp(hz, 10.0f, 20000.0f) / RATE); }

static struct {
    u64 now, hit, fired;        /* frames mixed so far; when bullets last struck a target, and when the cannon last sounded */
    float gun;                  /* how loud the cannon is */
    float loud[SFX_SEAT + 1];   /* of the own engine's parts in this stretch */
    float limit;                /* what the limiter takes off now */
    float aside;                /* and what the engine leaves to the cannon */
    float power, burn, on, seat, own, speed, load, cloud, falls, duck, sway;
    float wind[2], rush[2], rain[2], patter[2], shower[2], snow[2];
    double air_at, cloud_at, rain_at, patter_at, shower_at, snow_at;
    filter damp[2], gust[2], breech[2];
    float damp_g, gust_g;
    int lit;
    u32 bangs;
} m;
static float own[2u * MOST], others[2u * MOST], gun[2u * MOST];
static u32 count;               /* frames in this stretch */
static float engine_volume = 1.0f;
void ps2_sfx_engine(float volume) { engine_volume = clamp(volume, 0.0f, 2.0f); }

/* A heavy missile is let go, falls for a second, and then its motor lights.  The game has a sound
   for each: one of its own, and then the standard missile's or the QAAM's.  The recordings hold
   both, with a silence between: the first call plays them up to there, the second the rest.  A
   QAAM alone has one sound, and does not fall: its flame shows three fields later. */
#define FALLS (0.32 * RATE)     /* where that silence is */
#define LEAVES (0.05 * RATE)
#define ALONE (-1)
#define FALLING 8
static struct { const record *take; u64 since; float loud; int lit; } falling[FALLING];

static int lights(void) {       /* the one that has fallen longest, or -1 */
    int i, longest = -1;
    for (i = 0; i < FALLING; i++) if (falling[i].take) {
        u64 fell = m.now - falling[i].since;
        if (fell > (u64)(2.5 * RATE)) falling[i].take = NULL;
        else if (!falling[i].lit && fell > (u64)(0.5 * RATE)
                 && (longest < 0 || falling[i].since < falling[longest].since)) longest = i;
    }
    if (longest >= 0) falling[longest].lit = 1;
    return longest;
}

static void missile(int part, u32 voice, float rate, float l, float r) {
    int i, pick = 0;
    shot *s;
    if (part == ALONE) {
        const record *take;
        if (!(s = fire(SFX_SPECIAL, voice, rate, 1.0f, FALLS, l, r))) return;
        s->at = FALLS - LEAVES;
        take = s->from;
        if (!(s = fire(SFX_SPECIAL, voice, rate, 1.0f, 0.0, l, r))) return;
        s->from = take;
        s->end = (long)FALLS;
    } else if (part == 1) {
        if (!(s = fire(SFX_SPECIAL, voice, rate, 1.0f, 0.0, l, r))) return;
        s->end = (long)FALLS;
        for (i = 0; i < FALLING && falling[pick].take; i++)
            if (!falling[i].take || falling[i].since < falling[pick].since) pick = i;
        falling[pick].take = s->from;
        falling[pick].since = m.now;
        falling[pick].loud = fmaxf(l, r);
        falling[pick].lit = 0;
    } else if (falling[pick = part - 2].take) {     /* as loud against the first part as it was recorded */
        if (!(s = fire(SFX_SPECIAL, voice, rate, clamp(falling[pick].loud / fmaxf(l, r), 0.4f, 1.5f), FALLS, l, r))) return;
        s->from = falling[pick].take;
        s->end = (long)s->from->frames;
        falling[pick].take = NULL;
    }
}

/* Bullets on a target.  The game turns them down by three decibels for every hundred metres, while
   the own cannon stays as loud as ever: from half a kilometre on nothing would be left of them.
   What tells the player about a hit has to be heard from wherever one is possible, so it is
   measured against the cannon: as recorded at STRIKES metres, three decibels less at twice the way.
   As long as the cannon stays on the target the game reports up to fifteen hits a second.  Each
   lasts half a second, and together they are one crunch that does not grow louder: the more is
   left of the last one, the less the next adds. */
#define STRIKES 400.0f
static void strike(const ps2_sfx_voice *p, float rate, float l, float r) {
    float loud = fmaxf(l, r), want = loud * STRIKE, left = 0.0f;
    if (m.fired && m.now - m.fired < (u64)(1.5f * RATE))
        want = fmaxf(loud, m.gun * powf(STRIKES / clamp(p->metres, 150.0f, 2500.0f), 0.55f));
    if (m.hit) left = clamp((0.34f - (float)(m.now - m.hit) / RATE) / 0.18f, 0.0f, 1.0f);
    m.hit = m.now;
    if (loud < 0.01f) l = r = loud;     /* too coarse to tell the side by */
    fire(SFX_HIT, 99u, rate, sqrtf(1.0f - 0.65f * left), 0.0, l * want / loud, r * want / loud);
}

/* The cannon, in three parts: the barrels start to turn and the first rounds go, then a loop
   as long as the trigger is held, then the last rounds fade.  A touch of the trigger is still
   a short burst.  The shots of all three fall on the same beat. */
#define BEAT 1783u              /* frames from shot to shot, 27 a second */
#define FIRST 2592u             /* the first shot in the start's recording */
#define LEAD 178u               /* and in the end's; in the loop it is the first frame */
#define FROM (u32)(0.22f * RATE)        /* the loop comes in while the start goes out */
#define UNTIL (u32)(0.32f * RATE)
#define SHORTEST (u32)(0.185f * RATE)
#define LET_GO 192u             /* frames until the loop is out, once the end begins */
#define BURSTS 4
static struct burst {
    int state;                  /* 0: silent, 1: the trigger is held, 2: let go, 3: only the end sounds */
    u32 at, over, shift;        /* since the start; when the end begins; where in the loop */
    const record *start;        /* its beginning: each burst sounds a little different */
    float l, r, to_l, to_r;
} bursts[BURSTS];
static float once(const record *r, u32 at, int c) {
    return at < r->frames ? r->s[at * (u32)r->channels + (u32)(r->channels == 2 ? c : 0)] * UNIT : 0.0f;
}
static int trigger(void) {
    int i, pick = 0;
    for (i = 0; i < BURSTS; i++) {
        if (!bursts[i].state) { pick = i; break; }
        if (bursts[i].at > bursts[pick].at) pick = i;
    }
    bursts[pick] = (struct burst){ .state = 1, .over = ~0u, .shift = (u32)(unit() * 60.0f) * BEAT, .start = any_take(SFX_GUN_START) };
    return pick + 1;
}
static void release(ps2_sfx_voice *p, u32 voice) {
    if (p->role != SFX_GUN) { if (p->fired) let_go(voice); }
    else if (p->fired && bursts[p->fired - 1].state == 1) bursts[p->fired - 1].state = 2;
}
static void cannon(void) {
    const record *hold = book[SFX_GUN].take, *end = book[SFX_GUN_END].take;
    u32 k;
    int i, c;
    for (i = 0; i < BURSTS; i++) if (bursts[i].state) {
        struct burst *b = &bursts[i];
        float dl = (b->to_l - b->l) / (float)count, dr = (b->to_r - b->r) / (float)count;
        if (b->state < 3) {
            if (m.fired != m.now) m.gun = 0.0f;
            m.gun = fmaxf(m.gun, fmaxf(b->to_l, b->to_r));
            m.fired = m.now;
        }
        if (b->state == 2) {    /* the end begins just before a shot */
            u32 t = b->at > SHORTEST ? b->at : SHORTEST;
            b->over = t + BEAT - 1u - (t + 2u * BEAT - (FIRST - LEAD) - 1u) % BEAT;
            b->state = 3;
        }
        for (k = 0; k < count; k++, b->at++) {
            u32 t = b->at;
            float in = t <= FROM ? 0.0f : t >= UNTIL ? 1.0f : (float)(t - FROM) / (float)(UNTIL - FROM);
            float out = t < b->over ? 1.0f : t >= b->over + LET_GO ? 0.0f : 1.0f - (float)(t - b->over) / (float)LET_GO;
            float g[2] = { b->l, b->r }, first = sqrtf(1.0f - in) * out, rest = sqrtf(in) * out;
            u32 at = (t + b->shift + BEAT - FIRST % BEAT) % hold->frames;
            for (c = 0; c < 2; c++) {
                float x = 0.0f;
                if (first > 0.0f) x += first * once(b->start, t, c);
                if (rest > 0.0f) x += rest * once(hold, at, c);
                if (t >= b->over) x += once(end, t - b->over, c);
                gun[2u * k + (u32)c] += x * g[c];
            }
            b->l += dl; b->r += dr;
        }
        if (b->state == 3 && b->at > b->over + end->frames) b->state = 0;
    }
}

void ps2_sfx_reset(void) {
    memset(&m, 0, sizeof m);
    memset(shots, 0, sizeof shots);
    memset(bursts, 0, sizeof bursts);
    memset(falling, 0, sizeof falling);
    memset(&fly, 0, sizeof fly);
    scene_speed = scene_load = scene_inside = 0.0f;
    scene_bangs = 0;
    __atomic_store_n(&crashes_out, __atomic_load_n(&crashes_in, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
}

void ps2_sfx_about(u32 bank, u32 tone, u32 usual, int water, float metres) {
    about.bank = bank;
    about.tone = tone;
    about.usual = usual;
    about.water = water;
    about.metres = metres;
}

void ps2_sfx_key_on(ps2_sfx_voice *p, u32 voice, u32 wave, int loops) {
    float usual = (float)about.usual, metres = about.metres;
    int water = about.water;
    u32 bank = about.bank, tone = about.tone, i;
    memset(&about, 0, sizeof about);
    release(p, voice);
    memset(p, 0, sizeof *p);
    p->metres = metres;
    if (!ready || voice >= 48u) return;
    natural[voice] = 1881.0f;
    for (i = 0; i < sizeof stand_in / sizeof stand_in[0]; i++) if (stand_in[i].wave == wave) {
        p->role = stand_in[i].role;
        natural[voice] = (float)stand_in[i].pitch;
    }
    /* Shells use that explosion three octaves lower, as a rumble; that stays. */
    if (wave == BLAST_AWAY && usual > 0.0f && usual < 300.0f) p->role = SFX_NONE;
    if (p->role == SFX_BOMB && water) p->role = SFX_BOMB_SEA;
    if (p->role == SFX_SPECIAL) p->part = 1;
    else if (p->role == SFX_LAUNCH && bank == EFFECTS && (QAAM(tone) || STANDARD(tone))) {
        int fell = lights();
        if (fell >= 0) p->part = 2 + fell;
        else if (QAAM(tone)) p->part = ALONE;
        if (p->part) p->role = SFX_SPECIAL;
    }
    /* what is let go sounds the same in every view */
    if (usual > 0.0f && (p->role == SFX_LAUNCH || p->role == SFX_SPECIAL || p->role == SFX_DROP)) natural[voice] = usual;
    /* the own engine is always on the first voices */
    if (loops && voice < 5u && bank && bank != EFFECTS && (tone <= 3u || tone == 8u)) {
        p->role = tone == 8u ? SFX_SEAT : tone == 3u && wave == DRY_ROAR ? SFX_ROAR : SFX_IDLE + (int)tone;
        natural[voice] = usual > 0.0f ? usual : 1881.0f;
    }
    if (p->role > SFX_NONE && p->role <= SFX_LOOPS) p->at = (double)unit() * (book[p->role].take[0].frames - 1u);
}

void ps2_sfx_begin(u32 n) {
    count = n < MOST ? n : MOST;
    memset(own, 0, sizeof own);
    memset(others, 0, sizeof others);
    memset(gun, 0, sizeof gun);
    memset(m.loud, 0, sizeof m.loud);
}

/* Adds a loop.  spread: a recording with one channel is read at three places, to fill the
   space around the listener. */
static void loop(const record *r, double *at, float rate, int spread, const float from[2],
                 const float to[2], float *into) {
    u32 k;
    double n = r->frames, a = *at;
    float gl = from[0] * UNIT, gr = from[1] * UNIT;
    float dl = (to[0] * UNIT - gl) / (float)count, dr = (to[1] * UNIT - gr) / (float)count;
    if (a >= n) a = fmod(a, n);
    for (k = 0; k < count; k++) {
        float x = loop_at(r, a, 0), y = x;
        if (r->channels == 2) y = loop_at(r, a, 1);
        else if (spread) {
            double b = a + n / 3.0, c = a + n * 2.0 / 3.0;
            if (b >= n) b -= n;
            if (c >= n) c -= n;
            y = 0.86f * x + 0.51f * loop_at(r, b, 0);
            x = 0.86f * x + 0.51f * loop_at(r, c, 0);
        }
        into[2u * k] += x * gl; into[2u * k + 1u] += y * gr;
        gl += dl; gr += dr;
        a += rate;
        if (a >= n) a -= n;
    }
    *at = a;
}

void ps2_sfx_play(ps2_sfx_voice *p, u32 voice, u32 pitch, float l, float r) {
    float rate = clamp((float)pitch / natural[voice], 0.4f, 2.5f);
    if (p->role <= SFX_NONE) return;
    /* Whatever has a place in the world gets another pitch right after its start: the waveform's own,
       a semitone lower for every 260 metres to it.  Of a bomb's explosion a fifth of that is kept,
       and nothing of a hit, which would be half as short again and shrill. */
    if (p->role == SFX_BOMB || p->role == SFX_BOMB_SEA) rate = powf(rate, 0.2f);
    if (p->role == SFX_HIT) rate = 1.0f;
    l = fabsf(l); r = fabsf(r);
    if (p->role <= SFX_LOOPS) {
        float back = p->role >= SFX_NEAR && p->role <= SFX_DISTANT ? BESIDE
                   : p->role == SFX_PROP || p->role == SFX_PROP_NEAR ? BESIDE_PROP : 1.0f;
        float from[2] = { p->l * back, p->r * back }, to[2] = { l * back, r * back };
        int mine = own_engine(p->role);
        if (p->role == SFX_GUN) {
            struct burst *b;
            if (!p->fired) {
                if (l + r < 0.004f) return;
                p->fired = trigger();
                b = &bursts[p->fired - 1];
                b->l = l; b->r = r;
            } else b = &bursts[p->fired - 1];
            b->to_l = l; b->to_r = r;
            return;
        }
        if (mine) {     /* the turbine turns faster with more thrust; the game's never does */
            m.loud[p->role] = fmaxf(m.loud[p->role], fmaxf(l, r));
            rate *= p->role == SFX_IDLE ? 0.88f + 0.20f * m.power + 0.03f * m.burn
                                        : 0.94f + 0.08f * m.power + 0.03f * m.burn;
        }
        if (l + r + p->l + p->r > 1e-5f)
            loop(&book[p->role].take[0], &p->at, rate, mine, from, to, mine ? own : others);
        p->l = l; p->r = r;
        return;
    }
    if (!p->fired) {
        float loud = fmaxf(l, r);
        if (loud < (p->role == SFX_HIT ? 1e-5f : 0.002f)) return;       /* begins once it can be heard */
        if (p->role == SFX_BLAST) {     /* near and far explosions sound different */
            float near = clamp((loud - 0.05f) / 0.20f, 0.0f, 1.0f);
            fire(SFX_BLAST_FAR, voice, rate, sqrtf(1.0f - near * near), 0.0, l, r);
            fire(SFX_BLAST, voice, rate, near, 0.0, l, r);
        } else if (p->role == SFX_BOMB) {
            float near = clamp((THUMPS - p->metres) / (THUMPS - CRACKS), 0.0f, 1.0f), away = fminf(THUMPS / fmaxf(p->metres, 1.0f), 1.0f);
            fire(SFX_BOMB_FAR, voice, rate * (0.88f + 0.24f * unit()), sqrtf(1.0f - near * near) * away, 0.0, l, r);
            fire(SFX_BOMB, voice, rate * (0.97f + 0.06f * unit()), near, 0.0, l, r);
        } else if (p->part) missile(p->part, voice, rate * (0.97f + 0.06f * unit()), l, r);
        else if (p->role == SFX_HIT) strike(p, rate * (0.97f + 0.06f * unit()), l, r);
        else fire(p->role, voice, rate * (0.97f + 0.06f * unit()), 1.0f, 0.0, l, r);
        p->fired = 1;
    }
    for (int i = 0; i < SHOTS; i++) if (shots[i].from && shots[i].follows == (int)voice) {
        shots[i].to_l = l; shots[i].to_r = r;
    }
}

/* The voice ended.  What it started rings out. */
void ps2_sfx_stop(ps2_sfx_voice *p, u32 voice) {
    release(p, voice);
    memset(p, 0, sizeof *p);
    p->role = SFX_OVER;
}

static float soft(float x) {    /* straight up to 0.9, then bends towards 1; the limiter leaves little to do */
    float a = fabsf(x);
    if (a <= 0.9f) return x;
    a = 0.9f + 0.1f * tanhf((a - 0.9f) / 0.1f);
    return x < 0.0f ? -a : a;
}

/* Several explosions at once are turned down together for a moment: bending their deep bass
   instead would be heard as a crunch.  The whole stretch is known, so it can act in time. */
#define CEILING 0.88f
static void limit(float *x) {
    float most = 0.0f, want, from = 1.0f - m.limit, to;
    u32 k, ramp = count < 96u ? count : 96u;
    for (k = 0; k < 2u * count; k++) most = fmaxf(most, fabsf(x[k]));
    want = most > CEILING ? CEILING / most : 1.0f;
    to = want < from ? want : fminf(want, from + (1.0f - from) * pace(0.09f, count));
    if (want < from) for (k = 0; k < count; k++) {
        float g = k < ramp ? from + (to - from) * (float)k / (float)ramp : to;
        x[2u * k] *= g; x[2u * k + 1u] *= g;
    } else if (from < 1.0f || to < 1.0f) for (k = 0; k < count; k++) {
        float g = from + (to - from) * (float)k / (float)count;
        x[2u * k] *= g; x[2u * k + 1u] *= g;
    }
    m.limit = 1.0f - to;
}

void ps2_sfx_end(const float *rest, s16 *out) {
    static float hit[2u * MOST], air[2u * MOST], sum[2u * MOST];
    /* loudness of the engine's voices at full power and with the afterburner, in the view
       without a cockpit */
    float want_on = fmaxf(m.loud[SFX_IDLE], fmaxf(m.loud[SFX_BODY], m.loud[SFX_ROAR])) > 0.004f ? 1.0f : 0.0f;
    float want_burn = clamp(m.loud[SFX_BURNER] / 0.231f, 0.0f, 1.0f);
    float want_power = clamp(0.30f * m.loud[SFX_BODY] / 0.157f + 0.70f * m.loud[SFX_ROAR] / 0.259f, 0.0f, 1.0f);
    float slow = pace(0.35f, count), quick = pace(0.08f, count), engine, wind, pull, falls, g[2], to[2];
    /* the thrust, whatever the view: with it these two take over from the others */
    float high = m.loud[SFX_ROAR] + m.loud[SFX_BURNER], low = m.loud[SFX_IDLE] + m.loud[SFX_BODY];
    float thrust = clamp(high / (high + low + 1e-6f) / 0.757f, 0.0f, 1.0f), have = 0.0f, aside = 0.0f;
    u32 k;
    int i, c;
    if (!count) return;
    memset(hit, 0, sizeof hit);
    memset(air, 0, sizeof air);
    m.on += (want_on - m.on) * slow;
    m.power += (want_power - m.power) * slow;
    m.burn += (want_burn - m.burn) * slow;
    m.seat += ((m.loud[SFX_SEAT] > 0.01f ? 1.0f : 0.0f) - m.seat) * quick;
    m.speed += (scene_speed - m.speed) * slow;
    m.load += (scene_load - m.load) * slow;
    m.cloud += (scene_inside - m.cloud) * quick;
    m.falls += (scene_rain - m.falls) * quick;
    for (i = SFX_IDLE; i <= SFX_SEAT; i++) have += m.loud[i] * m.loud[i] * heard[i] * heard[i];
    engine = engine_volume * fminf((COAST + THRUST * thrust * thrust) / sqrtf(have + 1e-8f), ENGINE_MOST);
    engine = m.own == 0.0f ? engine : m.own + (engine - m.own) * slow;
    if (m.own == 0.0f) m.own = engine;
    m.sway += (unit() * 2.0f - 1.0f - m.sway) * pace(0.05f, count);
    if (m.on < 1e-4f && want_on == 0.0f) m.on = m.power = m.burn = 0.0f;

    if (ready) {
        cannon();
        if (!m.lit && want_burn > 0.25f) {
            m.lit = 1;
            if (m.on > 0.5f) fire(SFX_BURNER_ON, 99u, 1.0f, 1.0f, 0.0, 0.9f, 0.9f);
        } else if (m.lit && want_burn < 0.05f) m.lit = 0;
        if (scene_bangs != m.bangs) {
            m.bangs = scene_bangs;
            if (m.on > 0.5f) fire(SFX_BOOM, 99u, 0.85f, 1.0f, 0.0, 0.8f, 0.8f);
        }
        crash();
        /* the air, louder with speed and shaking when the aircraft turns hard */
        wind = m.on * clamp(m.speed / 300.0f, 0.0f, 1.6f);
        wind *= wind;
        pull = clamp((m.load - 2.5f) / 5.0f, 0.0f, 1.0f);
        to[0] = to[1] = 0.42f * wind * (1.0f + pull * (0.9f + 2.2f * m.sway)) * (1.0f - 0.25f * m.seat);
        if (to[0] < 0.0f) to[0] = to[1] = 0.0f;
        if (to[0] + m.wind[0] > 1e-5f) loop(&book[SFX_WIND].take[0], &m.air_at, 0.85f + 0.20f * clamp(m.speed / 400.0f, 0.0f, 1.2f), 1, m.wind, to, air);
        memcpy(m.wind, to, sizeof to);
        to[0] = to[1] = 0.20f * m.on * m.cloud * (1.0f + 0.4f * m.sway);
        if (to[0] < 0.0f) to[0] = to[1] = 0.0f;
        if (to[0] + m.rush[0] > 1e-5f) loop(&book[SFX_CLOUD].take[0], &m.cloud_at, 0.9f, 1, m.rush, to, others);
        memcpy(m.rush, to, sizeof to);
        /* Spray on the canopy: only inside a cloud, harder with speed, and strongest in the
           cockpit, where it is about 7 dB below the engine. */
        to[0] = to[1] = scene_snow ? 0.0f : m.on * (0.12f + 0.16f * m.seat) * m.cloud * clamp(m.speed / 200.0f, 0.3f, 1.4f);
        if (to[0] + m.rain[0] > 1e-5f) loop(&book[SFX_RAIN].take[0], &m.rain_at, 1.0f, 1, m.rain, to, others);
        memcpy(m.rain, to, sizeof to);
        /* Rain below the clouds: in the cockpit a dull patter of single drops, about 2 dB below that spray at
           200 m/s; in all other views a steady bright rush, 6 dB below that.  The speed changes neither.  Half
           the drops, half the power; but what falls counts for more than it is, or music and radio would
           cover light rain. */
        falls = m.on * sqrtf(clamp(1.6f * m.falls, 0.0f, 1.0f)) * (1.0f - m.cloud);
        to[0] = to[1] = 0.23f * falls * m.seat;
        if (to[0] + m.patter[0] > 1e-5f) loop(&book[SFX_PATTER].take[0], &m.patter_at, 1.0f, 1, m.patter, to, others);
        memcpy(m.patter, to, sizeof to);
        to[0] = to[1] = 0.107f * falls * (1.0f - m.seat);
        if (to[0] + m.shower[0] > 1e-5f) loop(&book[SFX_SHOWER].take[0], &m.shower_at, 1.0f, 1, m.shower, to, others);
        memcpy(m.shower, to, sizeof to);
        /* Snow does not patter.  The pilot hears a soft rush of air in slight gusts instead, as loud as
           the spray in the cockpit; from outside there is nothing. */
        to[0] = to[1] = scene_snow && scene_pilot ? m.on * 0.28f * m.cloud * clamp(m.speed / 200.0f, 0.3f, 1.4f) * (1.0f + 0.6f * m.sway) : 0.0f;
        if (to[0] + m.snow[0] > 1e-5f) loop(&book[SFX_SNOW].take[0], &m.snow_at, 1.0f, 1, m.snow, to, others);
        memcpy(m.snow, to, sizeof to);
    }

    for (i = 0; i < BURSTS; i++) if (bursts[i].state == 1)
        aside = fmaxf(aside, ASIDE * thrust * thrust * thrust * clamp(fmaxf(bursts[i].to_l, bursts[i].to_r) / 0.1f, 0.0f, 1.0f));
    aside = m.aside + (aside - m.aside) * pace(aside > m.aside ? 0.06f : 0.30f, count);
    for (i = 0; i < SHOTS; i++) if (shots[i].from) {
        shot *s = &shots[i];
        const record *r = s->from;
        float gl = s->l * s->weight * UNIT, gr = s->r * s->weight * UNIT;
        float dl = (s->to_l * s->weight * UNIT - gl) / (float)count, dr = (s->to_r * s->weight * UNIT - gr) / (float)count;
        long n = s->end, w = r->channels;
        for (k = 0; k < count; k++) {
            long a = (long)s->at, b = a + 1 < n ? a + 1 : n - 1, d = a + 2 < n ? a + 2 : n - 1;
            float t = (float)(s->at - (double)a);
            if (a >= n) { s->from = NULL; break; }
            if (s->at < s->first) { gl += dl; gr += dr; s->at += s->rate; continue; }
            hit[2u * k] += gl * between(r->s, (a ? a - 1 : 0) * w, a * w, b * w, d * w, t);
            hit[2u * k + 1u] += gr * between(r->s + w - 1, (a ? a - 1 : 0) * w, a * w, b * w, d * w, t);
            gl += dl; gr += dr;
            s->at += s->rate;
        }
        s->l = s->to_l; s->r = s->to_r;
    }

    /* the cockpit keeps some of the high part out, a cloud a little */
    g[0] = bend(18000.0f * powf(0.60f, m.cloud) * (1.0f - 0.70f * m.seat));
    g[1] = bend(1800.0f + 5200.0f * clamp(m.speed / 350.0f, 0.0f, 1.5f));
    const float muffle = bend(4200.0f);
    if (m.damp_g == 0.0f) { m.damp_g = g[0]; m.gust_g = g[1]; }
    for (k = 0; k < count; k++) {
        float loud = fmaxf(fmaxf(fabsf(hit[2u * k]), fabsf(hit[2u * k + 1u])), 0.8f * fmaxf(fabsf(gun[2u * k]), fabsf(gun[2u * k + 1u]))), t = (float)k / (float)count;
        float back = m.aside + (aside - m.aside) * t;
        m.duck += (loud - m.duck) * (loud > m.duck ? 0.0021f : 0.000046f);
        for (c = 0; c < 2; c++) {
            u32 q = 2u * k + (u32)c;
            float bed = run(&m.damp[c], own[q] * (m.own + (engine - m.own) * t) * (1.0f - back), m.damp_g + (g[0] - m.damp_g) * t)
                      + run(&m.gust[c], air[q], m.gust_g + (g[1] - m.gust_g) * t);
            /* inside the cockpit the cannon is felt: louder, without its high part */
            float shut = m.seat > 0.001f ? run(&m.breech[c], gun[q], muffle) : 0.0f, fire_ = gun[q] + (2.2f * shut - gun[q]) * m.seat;
            bed = (bed + others[q]) / (1.0f + 1.2f * m.duck) + fire_ * (1.0f + 0.5f * back);
            sum[q] = bed + hit[q] + rest[q];
        }
    }
    limit(sum);
    for (k = 0; k < 2u * count; k++) out[k] = (s16)lrintf(soft(sum[k]) * 32767.0f);
    m.own = engine;
    m.aside = aside;
    m.damp_g = g[0]; m.gust_g = g[1];
    m.now += count;
}
