/* Checks ps2_sfx.c without a sound card, game data or the real recordings. */
#include "ps2_sfx.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK(ok, ...) do { if (!(ok)) { printf("FAIL "); printf(__VA_ARGS__); printf(" (line %d)\n", __LINE__); fails++; } } while (0)
#define BLOCK 512u
#define RATE 48000
static int fails;
static float rest[2 * BLOCK];
static s16 sound[2 * RATE * 12];
static int logged;
void ps2_log(const char *fmt, ...) { (void)fmt; logged++; }

enum { IDLE = 0xB8004F78, ROAR = 0x797B4B54, BURNER = 0x1B757851, SEAT = 0xA9BC7321, GUN = 0x28F2CEDE,
       BLAST = 0xAA93399C, LAUNCH = 0x215E516A, FAR = 0xE0F6781C };

/* A stand-in: a tone, so that each can be told from the others; what plays once dies away. */
static s16 *made(u32 n, double hz, int channels, int fades) {
    s16 *s = malloc(n * 2u * (u32)channels);
    u32 k;
    int c;
    for (k = 0; k < n; k++) for (c = 0; c < channels; c++)
        s[k * (u32)channels + (u32)c] = (s16)(4000.0 * sin(6.2831853 * hz * k / RATE) * (fades ? exp(-3.0 * k / n) * (n - k) / n : 1.0));
    return s;
}
/* A heavy missile: one tone while it is let go, a silence, and another from where its motor lights. */
static s16 *heavy(u32 n) {
    s16 *s = made(n, 5200, 2, 1), *t = made(n, 6100, 2, 1);
    memset(s + 2 * 12000, 0, 2 * 3600 * sizeof *s);
    memcpy(s + 2 * 15600, t, 2 * (n - 15600) * sizeof *s);
    free(t);
    return s;
}
static double tone(u32 from, u32 n, double hz) {        /* how strong one frequency is */
    double a = 0.0, b = 0.0;
    u32 k;
    for (k = 0; k < n; k++) {
        double x = (sound[2 * (from + k)] + sound[2 * (from + k) + 1]) / 65536.0;
        a += x * cos(6.2831853 * hz * k / RATE); b += x * sin(6.2831853 * hz * k / RATE);
    }
    return 2.0 * sqrt(a * a + b * b) / n;
}
static double about(u32 from, u32 n, double hz) {       /* or one up to a fifteenth beside it */
    double most = 0.0, f;
    for (f = hz * 0.94; f < hz * 1.07; f += 0.5 * RATE / n) most = fmax(most, tone(from, n, f));
    return most;
}
static int peak(u32 from, u32 n) {
    int most = 0;
    u32 k;
    for (k = 2 * from; k < 2 * (from + n); k++) if (abs(sound[k]) > most) most = abs(sound[k]);
    return most;
}
static double channel(u32 from, u32 n, int c) {         /* how loud one side is */
    double sum = 0.0;
    u32 k;
    for (k = from; k < from + n; k++) sum += (double)sound[2 * k + (u32)c] * sound[2 * k + (u32)c];
    return sqrt(sum / n) / 32768.0;
}
static u32 now;
static struct { ps2_sfx_voice v; u32 pitch; float l, r; int on; } voice[48];
static void key(u32 i, u32 wave, u32 pitch, float l, float r) {
    ps2_sfx_key_on(&voice[i].v, i, wave, 1);
    voice[i].pitch = pitch; voice[i].l = l; voice[i].r = r; voice[i].on = 1;
}
static void off(u32 i) { if (voice[i].on) ps2_sfx_stop(&voice[i].v, i); voice[i].on = 0; }
static void play(u32 frames) {
    u32 end = now + frames, i;
    while (now < end) {
        u32 n = end - now < BLOCK ? end - now : BLOCK;
        ps2_sfx_begin(n);
        for (i = 0; i < 48; i++) if (voice[i].on) ps2_sfx_play(&voice[i].v, i, voice[i].pitch, voice[i].l, voice[i].r);
        ps2_sfx_end(rest, sound + 2u * now);
        now += n;
    }
}
static void fresh(void) {
    u32 i;
    for (i = 0; i < 48; i++) off(i);
    ps2_sfx_reset();
    now = 0;
}
static void engine(float power, float burn) {
    if (!voice[0].on) { key(0, IDLE, 1881, 0, 0); key(2, ROAR, 1881, 0, 0); key(3, BURNER, 1881, 0, 0); }
    voice[0].l = voice[0].r = 0.1f; voice[2].l = voice[2].r = 0.259f * power; voice[3].l = voice[3].r = 0.231f * burn;
}

int main(int argc, char **argv) {
    static const struct { const char *name; double hz; } give[] = {
        { "loop-idle", 300 }, { "loop-body", 500 }, { "loop-roar", 700 }, { "loop-burner", 1100 }, { "loop-seat", 1300 },
        { "loop-near", 1700 }, { "loop-whine", 1900 }, { "loop-far", 2300 }, { "loop-distant", 2900 }, { "loop-prop", 3100 },
        { "loop-prop-near", 3700 }, { "loop-gun", 4100 }, { "loop-wind", 250 }, { "loop-cloud", 350 }, { "loop-rain", 4300 },
        { "loop-snow", 4900 }, { "loop-patter", 4550 }, { "loop-shower", 5050 },
        { "blast-1", 900 }, { "blast-2", 900 }, { "blast-3", 900 }, { "blast-far-1", 200 }, { "launch-1", 1500 }, { "launch-2", 1500 },
        { "pass-1", 2100 }, { "gun-start-1", 3500 }, { "gun-start-2", 3500 }, { "gun-end", 2500 }, { "burner-on", 2700 }, { "hit-1", 3300 },
        { "special-1", 5200 }, { "drop-1", 5600 }, { "bomb-1", 400 },
        { "bomb-sea-1", 4700 }, { "bomb-far-1", 800 },
    };
    double at[3] = { 0.0, 0.0, 2000.0 }, t = 0.0, clear, quiet, spent;
    ps2_sfx_voice v;
    clock_t began;
    s16 *s = made(RATE, 600, 2, 1);
    u32 i;
    (void)argc; (void)argv;

    for (i = 0; i < sizeof give / sizeof give[0]; i++) {
        int loops = !strncmp(give[i].name, "loop", 4), wide = !loops || !strcmp(give[i].name, "loop-gun");
        CHECK(ps2_sfx_give(give[i].name, !strcmp(give[i].name, "special-1") ? heavy(2 * RATE) : made(2 * RATE, give[i].hz, wide ? 2 : 1, !loops), 2 * RATE, wide ? 2 : 1), "%s", give[i].name);
    }
    ps2_sfx_crash(0, 1.0f, 100.0f, 0.0f);
    CHECK(!ps2_sfx_give("loop-idle", s, RATE, 1) && !ps2_sfx_give("loop-nothing", s, RATE, 1), "unknown and double names are refused");
    ps2_sfx_ready();
    ps2_sfx_key_on(&v, 0, IDLE, 1);
    CHECK(logged && v.role == SFX_NONE, "with a recording missing the game's own effects stay");
    CHECK(ps2_sfx_give("boom", s, RATE, 2) == SFX_BOOM, "boom");
    ps2_sfx_ready();
    ps2_sfx_key_on(&v, 9, 0x12345678u, 1);
    CHECK(v.role == SFX_NONE, "unknown waveforms stay");
    ps2_sfx_about(12, 2, 1881, 0, 0); ps2_sfx_key_on(&v, 3, 0x12345678u, 1);
    CHECK(v.role == SFX_ROAR, "another aircraft's engine is known by its number");
    ps2_sfx_about(9, 8, 1993, 0, 0); ps2_sfx_key_on(&v, 3, 0x12345678u, 1);
    CHECK(v.role == SFX_SEAT, "and what is heard of it in the cockpit");
    ps2_sfx_about(12, 3, 1881, 0, 0); ps2_sfx_key_on(&v, 3, ROAR, 1);
    CHECK(v.role == SFX_ROAR, "one without an afterburner has none");
    ps2_sfx_about(12, 2, 1881, 0, 0); ps2_sfx_key_on(&v, 2, 0x12345678u, 0);
    CHECK(v.role == SFX_NONE, "but only a loop");
    ps2_sfx_about(0, 2, 1881, 0, 0); ps2_sfx_key_on(&v, 2, 0x12345678u, 1);
    CHECK(v.role == SFX_NONE, "the menus have no engine");
    ps2_sfx_about(10, 2, 1881, 0, 0); ps2_sfx_key_on(&v, 2, 0x12345678u, 1);
    CHECK(v.role == SFX_NONE, "nor have the effects");

    fresh();
    play(RATE);
    CHECK(peak(0, RATE) == 0, "silence stays silent");
    for (i = 0; i < 2 * BLOCK; i++) rest[i] = 0.25f * sinf((float)i);
    play(BLOCK);
    for (i = 0, spent = 0.0; i < 2 * BLOCK; i++) spent = fmax(spent, fabs(sound[2 * RATE + i] / 32767.0 - rest[i]));
    CHECK(spent < 0.0001, "other sounds pass unchanged");
    memset(rest, 0, sizeof rest);

    fresh();                            /* loudness, side and pitch are the game's */
    key(20, FAR, 920, 0.4f, 0.1f);
    play(3 * RATE);
    clear = tone(RATE, RATE, 2300);
    CHECK(fabs(clear / (0.17 * 0.25 * 4000.0 / 8192.0) - 1.0) < 0.08, "another aircraft follows the game, in the background");
    CHECK(abs(sound[2 * RATE]) >= 0 && peak(RATE, RATE) > 1.5 * 32767 * clear, "and on the side it asks");
    voice[20].pitch = 1840;
    play(RATE);
    CHECK(tone(3 * RATE + 4800, 40000, 4600) > 0.8 * clear, "and as high");
    off(20);
    play(RATE);
    CHECK(peak(4 * RATE + 4800, 40000) < 4, "and ends when the game ends it");
    CHECK(voice[20].v.role == SFX_OVER, "without the old waveform coming back");

    fresh();
    key(26, LAUNCH, 4200, 0.5f, 0.5f);
    play(4800);
    CHECK(about(0, 4800, 1500) > 0.05, "an effect is heard at once");
    off(26);
    play(3 * RATE);
    CHECK(about(4800, 4800, 1500) > 0.03, "and rings out after its voice has ended");
    CHECK(peak(now - 4800, 4800) == 0, "then stops");

    fresh();
    key(26, BLAST, 750, 0.5f, 0.5f); play(RATE);
    CHECK(tone(0, 9600, 900) > 0.05 && tone(0, 9600, 200) < 0.01, "a near explosion");
    fresh();
    key(26, BLAST, 750, 0.04f, 0.04f); play(RATE);
    CHECK(tone(0, 9600, 200) > 0.004 && tone(0, 9600, 900) < 0.002, "a far one");
    fresh();
    for (i = 6; i < 46; i++) key(i, BLAST, 750, 1.0f, 1.0f);
    play(RATE);
    CHECK(peak(0, RATE) > 25000 && peak(0, RATE) <= 32767, "many at once stay in range");

    fresh();
    key(8, GUN, 1881, 0.3f, 0.3f); play(RATE);
    CHECK(tone(960, 4800, 3500) > 0.05 && tone(960, 4800, 4100) < 0.004, "the gun starts");
    CHECK(tone(RATE / 2, 9600, 4100) > 0.08 && tone(RATE / 2, 9600, 3500) < 0.004, "keeps firing");
    off(8); play(RATE);
    CHECK(tone(RATE + 2400, 4800, 2500) > 0.02 && tone(RATE + 2400, 4800, 4100) < 0.004, "and fades when it stops");
    play(2 * RATE);
    CHECK(peak(now - 4800, 4800) == 0, "to silence");
    fresh();
    key(8, GUN, 1881, 0.3f, 0.3f); play(BLOCK); off(8); play(RATE);
    CHECK(tone(6000, 4800, 3500) > 0.03 && tone(15000, 4800, 2500) > 0.02 && tone(15000, 4800, 3500) < 0.004, "a touch of the trigger is a short burst");
    fresh();
    for (i = 0; i < 9; i++) { key(8, GUN, 1881, 0.1f, 0.1f); play(RATE / 10); }     /* never let go in between */
    off(8); play(3 * RATE);
    CHECK(peak(now - 4800, 4800) == 0, "no burst is left behind");

    fresh(); engine(1.0f, 1.0f); play(2 * RATE); quiet = about(RATE, 9600, 1150);
    key(8, GUN, 1881, 0.3f, 0.3f); play(RATE); clear = about(2 * RATE + RATE / 2, 9600, 1150);
    CHECK(clear > 0.5 * quiet && clear < 0.8 * quiet, "at full power the engine makes room for the cannon");
    off(8); play(3 * RATE);
    CHECK(about(now - 9600, 9600, 1150) > 0.95 * quiet, "and comes back");
    fresh();                            /* special weapons have their own sounds, in every view */
    {   static const struct { u32 tone, wave, usual; int special; const char *what; } let_go[] = {
            { 22, LAUNCH, 4224, 0, "the standard missile" }, { 23, LAUNCH, 3763, 0, "the same from the cockpit" },
            { 24, 0xA0E4F019u, 1493, 0, "the same from outside" }, { 25, LAUNCH, 3552, 0, "another aircraft's" },
            { 35, LAUNCH, 3987, 0, "rockets" }, { 29, LAUNCH, 4224, 1, "the QAAM" },
            { 30, LAUNCH, 3987, 1, "the same from the cockpit" }, { 31, 0xA0E4F019u, 2112, 1, "the same from outside" },
            { 41, 0x523AABF3u, 860, 1, "another special missile" } };
        for (i = 0; i < sizeof let_go / sizeof let_go[0]; i++) {
            fresh(); ps2_sfx_about(10, let_go[i].tone, let_go[i].usual, 0, 0);
            key(26, let_go[i].wave, let_go[i].usual, 0.5f, 0.5f); play(4800);
            CHECK(about(0, 4800, let_go[i].special ? 5200 : 1500) > 0.05 && about(0, 4800, let_go[i].special ? 1500 : 5200) < 0.01, let_go[i].what);
        }
    }
    fresh(); key(26, 0x523AABF3u, 860, 0.5f, 0.5f); play(4800); clear = about(0, 4800, 5200);
    CHECK(clear > 0.05, "the other special missiles");
    fresh(); for (i = 26; i < 29; i++) key(i, 0x523AABF3u, 860, 0.5f, 0.5f);
    play(4800);
    CHECK(about(0, 4800, 5200) < 2.2 * clear, "three at once are a salvo, not three times as loud");
    {   static const struct { u32 tone, wave, usual; const char *what; } motor[] = {      /* it falls, and lights when the game says so */
            { 22, LAUNCH, 4224, "a heavy missile lights" }, { 23, LAUNCH, 3763, "the same from the cockpit" }, { 24, 0xA0E4F019u, 1493, "the same from outside" },
            { 29, LAUNCH, 4224, "one of several" }, { 31, 0xA0E4F019u, 2112, "the same from outside" } };
        for (i = 0; i < sizeof motor / sizeof motor[0]; i++) {
            fresh(); ps2_sfx_about(10, 41, 860, 0, 0); key(26, 0x523AABF3u, 860, 0.5f, 0.5f); play(46560);
            CHECK(about(0, 4800, 5200) > 0.05 && peak(17000, 29560) == 0, "a heavy missile falls in silence");
            ps2_sfx_about(10, motor[i].tone, motor[i].usual, 0, 0); key(27, motor[i].wave, motor[i].usual, 0.7f, 0.7f); play(9600);
            CHECK(about(46560 + 960, 4800, 6100) > 0.05 && about(46560 + 960, 4800, 5200) < 0.01 && about(46560 + 960, 4800, 1500) < 0.01, motor[i].what);
            quiet = about(46560 + 960, 4800, 6100);
            ps2_sfx_about(10, 22, 4224, 0, 0); key(28, LAUNCH, 4224, 0.5f, 0.5f); play(4800);
            CHECK(about(now - 4800, 4800, 1500) > 0.05, "and the next is a standard missile again");
        }
    }
    fresh(); for (i = 26; i < 29; i++) { ps2_sfx_about(10, 41, 860, 0, 0); key(i, 0x523AABF3u, 860, 0.5f, 0.5f); }
    play(46560);
    for (i = 30; i < 33; i++) { ps2_sfx_about(10, 29, 4224, 0, 0); key(i, LAUNCH, 4224, 0.7f, 0.7f); }
    play(9600);
    CHECK(about(46560 + 960, 4800, 6100) > quiet && about(46560 + 960, 4800, 6100) < 2.2 * quiet && about(46560 + 960, 4800, 5200) < 0.01, "three light at once, as a salvo");
    fresh(); ps2_sfx_about(10, 29, 4224, 0, 0); key(26, LAUNCH, 4224, 0.5f, 0.5f); play(RATE);
    CHECK(about(0, 2200, 5200) > 0.05 && about(0, 2200, 6100) < 0.01, "the QAAM is let go");
    CHECK(about(3100, 4800, 6100) > 0.05, "and lights three fields later");
    clear = about(3100, 4800, 6100);
    fresh(); ps2_sfx_about(10, 41, 860, 0, 0); key(26, 0x523AABF3u, 860, 0.5f, 0.5f); play(46560);
    ps2_sfx_about(10, 29, 4224, 0, 0); key(27, LAUNCH, 4224, 0.5f, 0.5f); play(9600);
    CHECK(clear > 0.8 * about(46560 + 700, 4800, 6100) && clear < 1.25 * about(46560 + 700, 4800, 6100), "as loud as one that fell first");
    fresh(); ps2_sfx_about(10, 41, 860, 0, 0); key(26, 0x523AABF3u, 860, 0.5f, 0.5f); play(3 * RATE);
    ps2_sfx_about(10, 22, 4224, 0, 0); key(27, LAUNCH, 4224, 0.5f, 0.5f); play(4800);
    CHECK(about(now - 4800, 4800, 1500) > 0.05, "one that never lit is forgotten");
    fresh(); key(26, 0xE5339EA4u, 383, 0.5f, 0.5f); play(4800);
    CHECK(about(0, 4800, 5600) > 0.05, "a bomb is let go");
    fresh(); ps2_sfx_about(10, 77, 684, 0, 0); key(26, 0x325BFF2Cu, 650, 0.5f, 0.5f); play(4800);
    CHECK(about(0, 4800, 400) > 0.05 && about(0, 4800, 4700) < 0.01, "and goes off on land");
    fresh(); ps2_sfx_about(10, 78, 407, 1, 0); key(26, 0x325BFF2Cu, 650, 0.5f, 0.5f); play(4800);
    CHECK(about(0, 4800, 4700) > 0.05 && about(0, 4800, 400) < 0.01, "or in the water");
    for (i = 0; i < 2; i++) {           /* the pitch it starts with does not count: the game sets another at once */
        double hz = i ? 4700 : 400;
        fresh(); ps2_sfx_about(10, 77 + i, i ? 407 : 684, (int)i, 0); key(26, 0x325BFF2Cu, 463, 0.5f, 0.5f); voice[26].pitch = 817; play(4800);
        clear = about(0, 4800, hz * 1.05);
        CHECK(clear > 0.05 && about(0, 4800, hz * 1.26) < 0.1 * clear && about(0, 4800, hz * 2.0) < 0.1 * clear, "close by it is a little higher, not twice as high");
    }
    {   static const float metres[] = { 1100, 1450, 1750, 3500 };
        double crack[4], thump[4];
        for (i = 0; i < 4; i++) {
            fresh(); ps2_sfx_about(10, 78, 684, 0, metres[i]); key(26, 0x325BFF2Cu, 650, 0.5f, 0.5f); play(4800);
            crack[i] = about(0, 4800, 400); thump[i] = fmax(fmax(about(0, 4800, 715), about(0, 4800, 800)), about(0, 4800, 880));
        }
        CHECK(crack[0] > 0.05 && thump[0] < 0.01, "a bomb nearby cracks");
        CHECK(crack[1] > 0.02 && crack[1] < 0.9 * crack[0] && thump[1] > 0.02, "farther away it is duller");
        CHECK(crack[2] < 0.01 && thump[2] > 0.05, "from 1.7 kilometres on it only thumps, or a row of them is heard as a gun");
        CHECK(crack[3] < 0.01 && thump[3] > 0.4 * thump[2] && thump[3] < 0.6 * thump[2], "and twice as far away it is half as loud");
    }
    fresh(); ps2_sfx_about(10, 60, 684, 0, 0); key(26, 0x17E4387Fu, 684, 0.5f, 0.5f); play(4800);
    CHECK(voice[26].v.role == SFX_OVER && peak(0, 4800) == 0, "the game's extra layer of a near one is silent");
    off(26);
    fresh(); ps2_sfx_about(10, 60, 684, 0, 0); key(26, 0xB6D343B3u, 750, 0.06f, 0.06f); play(9600);
    CHECK(tone(0, 9600, 200) > 0.004 && tone(0, 9600, 900) < 0.002, "an aircraft explodes far away");
    fresh(); ps2_sfx_about(10, 60, 91, 0, 0); key(26, 0xB6D343B3u, 91, 0.5f, 0.5f);
    CHECK(voice[26].v.role == SFX_NONE, "but the rumble the game makes of it for shells stays");
    fresh(); ps2_sfx_about(10, 78, 407, 1, 0); key(25, 0xE5339EA4u, 383, 0.0f, 0.0f); key(26, 0x325BFF2Cu, 650, 0.5f, 0.5f); play(4800);
    CHECK(about(0, 4800, 400) > 0.05, "what is said about one voice is not kept for the next");

    fresh(); ps2_sfx_about(10, 40, 1220, 0, 400); key(26, 0xDEFEA05Cu, 1762, 0.1f, 0.1f); play(9600); clear = about(0, 4800, 3300);
    CHECK(clear > 0.05 && about(0, 4800, 4700) < 0.1 * clear, "bullets of others on a target; the game bends their pitch, here they are not faster than recorded");
    {   /* one's own: the game takes 3 dB off for every 100 m, but the cannon stays as loud and would cover them */
        static const float metres[] = { 142, 400, 508, 813 }, loud[] = { 0.237f, 0.107f, 0.067f, 0.026f };
        double heard[4], one = clear / 0.23;            /* a hit of loudness 1 */
        for (i = 0; i < 4; i++) {
            fresh(); key(8, 0x28F2CEDEu, 1881, 0.2676f, 0.2676f); play(24000);
            ps2_sfx_about(10, 40, 1220, 0, metres[i]); key(26, 0xDEFEA05Cu, 1762, loud[i], loud[i]); play(9600);
            heard[i] = about(24000, 4800, 3300) / one / 0.2676;
        }
        CHECK(heard[1] > 0.9 && heard[1] < 1.1, "400 m away they are as loud as they were recorded beside the cannon, not %.2f times", heard[1]);
        CHECK(heard[0] > 1.5 && heard[0] < 1.9 && heard[2] > 0.8 && heard[2] < 0.96 && heard[3] > 0.6 && heard[3] < 0.76, "closer they are louder, farther away quieter, but always heard (%.2f %.2f %.2f)", heard[0], heard[2], heard[3]);
        /* the game reports up to fifteen a second: each is heard, together they do not get louder and louder */
        fresh(); key(8, 0x28F2CEDEu, 1881, 0.2676f, 0.2676f); play(24000);
        for (i = 0; i < 45; i++) { ps2_sfx_about(10, 40, 1220, 0, 400); key(26 + i % 8, 0xDEFEA05Cu, 1762, 0.107f, 0.107f); play(3200); }
        {   double least = 1e9, most = 0;
            for (i = 0; i + 9600 <= 45 * 3200; i += 9600) { double level = about(24000 + i, 9600, 3300) / one / 0.2676; least = fmin(least, level); most = fmax(most, level); }
            CHECK(least > 0.35 && most < 1.7, "while they keep striking they are steadily heard (%.2f to %.2f)", least, most);
        }
        fresh(); key(8, 0x28F2CEDEu, 1881, 0.2676f, 0.2676f); play(24000); off(8); play(2 * RATE);
        ps2_sfx_about(10, 40, 1220, 0, 813); key(26, 0xDEFEA05Cu, 1762, 0.026f, 0.026f); play(9600);
        CHECK(about(24000 + 2 * RATE, 4800, 3300) / one < 0.08, "two seconds after the last shot they are somebody else's");
    }

    fresh();                            /* the afterburner lights with a thump, once */
    engine(1.0f, 0.0f); play(2 * RATE);
    CHECK(tone(RATE, RATE, 2700) < 0.002, "no thump without it");
    engine(1.0f, 1.0f); play(RATE);
    CHECK(tone(2 * RATE, RATE, 2700) > 0.01, "the afterburner lights");
    play(4 * RATE);
    CHECK(tone(5 * RATE, RATE, 2700) < 0.002, "once");

    fresh();                            /* the engine follows the throttle */
    engine(0.0f, 0.0f); voice[0].l = voice[0].r = 0.165f; play(3 * RATE); quiet = peak(2 * RATE, RATE);
    fresh(); engine(1.0f, 0.0f); play(3 * RATE); clear = peak(2 * RATE, RATE);
    CHECK(clear > 1.5 * quiet && quiet > 1000, "the engine is quieter with the throttle closed");
    fresh(); engine(0.0f, 0.0f); voice[0].l = voice[0].r = 0.33f; play(3 * RATE);
    CHECK(fabs(peak(2 * RATE, RATE) / quiet - 1.0) < 0.1, "whatever the game's own balance");
    fresh(); engine(1.0f, 1.0f); play(3 * RATE); clear = peak(2 * RATE, RATE);
    fresh(); ps2_sfx_engine(0.5f); engine(1.0f, 1.0f); play(3 * RATE);
    CHECK(fabs(peak(2 * RATE, RATE) / clear - 0.5) < 0.05, "and as loud as it is wanted");
    ps2_sfx_engine(1.0f);
    fresh(); engine(1.0f, 1.0f); play(2 * RATE);
    for (i = 0; i < 4; i++) voice[i].l = voice[i].r = 0.002f;
    play(2 * RATE);
    CHECK(peak(3 * RATE + 24000, 24000) < 0.15 * clear, "it fades when the game fades it");

    fresh();                            /* a cloud hardly changes the engine, it adds spray on the canopy */
    engine(1.0f, 1.0f); play(4 * RATE); clear = about(3 * RATE, 9600, 1150);
    fresh(); engine(1.0f, 1.0f);
    for (i = 0; i < 4; i++) { ps2_sfx_cloud(1.0f, 0.0f, 0, 1); play(RATE); }
    quiet = about(3 * RATE, 9600, 1150);
    CHECK(quiet > 0.85 * clear && quiet < 1.1 * clear, "a cloud leaves the engine as it is");
    CHECK(tone(3 * RATE, RATE, 4300) > 0.01, "spray rattles on the canopy");
    CHECK(tone(3 * RATE, RATE, 4900) < 0.0005, "and there is no snow in it");
    CHECK(tone(3 * RATE, RATE, 4550) < 0.0005 && tone(3 * RATE, RATE, 5050) < 0.0005, "nor the rain below it");
    for (i = 0; i < 6; i++) {           /* rain below the clouds: what it sounds like depends on the view, not on the speed */
        static const struct { float inside, rain; int cockpit; double fast; } way[] = {
            { 0, 1, 1, 120 }, { 0, 1, 1, 480 }, { 0, 0.25f, 1, 120 }, { 0, 1, 0, 120 }, { 0, 1, 0, 480 }, { 1, 1, 1, 120 } };
        static double patter[6], shower[6];
        int k, n;
        fresh(); engine(0.6f, 0.0f);
        if (way[i].cockpit) key(4, SEAT, 1881, 0.2f, 0.2f);
        for (n = 0; n < 4; n++) {
            for (k = 0; k < 60; k++) { t += 1.0 / 59.94; at[0] += way[i].fast / 59.94; ps2_sfx_fly(at, t); }
            ps2_sfx_cloud(way[i].inside, way[i].rain, 0, 1);
            play(RATE);
        }
        patter[i] = tone(3 * RATE, RATE, 4550); shower[i] = tone(3 * RATE, RATE, 5050);
        if (i < 5) continue;
        CHECK(patter[0] > 0.01 && shower[0] < 0.0005, "in the cockpit rain patters on the canopy: %.4f %.4f", patter[0], shower[0]);
        CHECK(shower[3] > 0.004 && patter[3] < 0.0005, "without one, and from outside, it rushes: %.4f %.4f", shower[3], patter[3]);
        CHECK(fabs(patter[1] / patter[0] - 1.0) < 0.03 && fabs(shower[4] / shower[3] - 1.0) < 0.03, "at any speed alike");
        CHECK(fabs(patter[2] / patter[0] - 0.63) < 0.03, "a quarter of the drops is still heard, two thirds as strong: %.2f", patter[2] / patter[0]);
        CHECK(patter[5] < 0.0005 && shower[5] < 0.0005 && tone(3 * RATE, RATE, 4300) > 0.01, "in a cloud there is its spray instead");
    }
    ps2_sfx_cloud(0.0f, 0.0f, 0, 1);
    for (i = 0; i < 2; i++) {           /* snow does not: it rushes past, and faster is louder */
        int k, n;
        fresh(); engine(1.0f, 1.0f);
        for (n = 0; n < 4; n++) {
            for (k = 0; k < 60; k++) { t += 1.0 / 59.94; at[0] += (i ? 240.0 : 120.0) / 59.94; ps2_sfx_fly(at, t); }
            ps2_sfx_cloud(1.0f, 0.0f, 1, 1);
            play(RATE);
        }
        CHECK(tone(3 * RATE, RATE, 4300) < 0.0005, "snow does not patter");
        if (i) clear = tone(3 * RATE, RATE, 4900); else quiet = tone(3 * RATE, RATE, 4900);
    }
    CHECK(quiet > 0.01 && fabs(clear / quiet - 2.0) < 0.2, "a cloud of snow rushes past the pilot, twice as loud at twice the speed");
    ps2_sfx_cloud(1.0f, 0.0f, 1, 0); play(RATE);
    CHECK(tone(4 * RATE + 4800, RATE - 4800, 4900) < 0.0005, "and is silent from outside");

    fresh();                            /* the air grows with speed; a bang at the speed of sound */
    engine(0.5f, 0.0f);
    for (i = 0; i < 300; i++) { t += 1.0 / 59.94; at[0] += 100.0 / 59.94; ps2_sfx_fly(at, t); }
    play(2 * RATE);
    quiet = about(RATE, 9600, 225);
    for (i = 0; i < 300; i++) { t += 1.0 / 59.94; at[0] += 330.0 / 59.94; ps2_sfx_fly(at, t); }
    play(3 * RATE);
    clear = about(4 * RATE, 9600, 250);
    CHECK(clear > 3.0 * quiet, "wind grows with speed");
    for (i = 0; i < 120; i++) { t += 1.0 / 59.94; at[0] += 400.0 / 59.94; ps2_sfx_fly(at, t); }
    play(RATE);
    CHECK(tone(5 * RATE, RATE, 510) > 0.02, "a bang at the speed of sound");
    for (i = 0; i < 4; i++) off(i);
    play(6 * RATE);
    CHECK(peak(now - RATE, RATE) < 4, "silent again after the flight");

    /* a wreck comes down: a deep explosion and what a bomb throws up there, on its side, quieter from far away */
    fresh();
    ps2_sfx_crash(1, 1.0f, 500.0f, 0.0f);
    play(RATE);
    clear = channel(0, RATE, 0);
    CHECK(about(2400, 9600, 200 * 0.68) > 0.01 && about(2400, 9600, 4700 * 0.72) > 0.01 && about(2400, 9600, 400 * 0.85) < 0.003, "into the sea");
    CHECK(fabs(channel(0, RATE, 1) / clear - 1.0) < 0.02, "one straight ahead is on both sides");
    fresh();
    ps2_sfx_crash(0, 1.0f, 500.0f, 0.0f);
    play(RATE);
    CHECK(about(2400, 9600, 200 * 0.68) > 0.01 && about(2400, 9600, 400 * 0.85) > 0.01 && about(2400, 9600, 4700 * 0.72) < 0.002, "to the ground");
    fresh();
    ps2_sfx_crash(0, 1.0f, 2400.0f, 0.0f);
    play(RATE);
    CHECK(about(2400, 9600, 800 * 0.85) > 0.005 && about(2400, 9600, 200 * 0.68) > 0.005 && about(2400, 9600, 400 * 0.85) < 0.003, "to the ground far away");
    fresh();
    ps2_sfx_crash(1, 1.0f, 2400.0f, 0.0f);
    play(RATE);
    quiet = channel(0, RATE, 0);
    CHECK(quiet / clear > 0.42 && quiet / clear < 0.58, "at twice the way half as loud: %.2f", quiet / clear);
    fresh();
    ps2_sfx_crash(1, 1.0f, 60000.0f, 0.0f);
    play(RATE);
    CHECK(peak(0, RATE) == 0, "one 60 km away is not heard");
    fresh();
    ps2_sfx_crash(1, 1.0f, 500.0f, -1.0f);
    play(RATE);
    CHECK(channel(0, RATE, 0) > 4.0 * channel(0, RATE, 1) && channel(0, RATE, 1) > 0.0, "one on the left is on the left");
    fresh();
    ps2_sfx_crash(1, 2.6f, 500.0f, 0.0f);
    play(RATE);
    CHECK(channel(0, RATE, 0) > 1.15 * clear && about(2400, 9600, 4700 * 0.72 * 0.89) > 0.01, "a bomber is louder and lower");
    fresh();
    for (i = 0; i < 40; i++) ps2_sfx_crash((int)(i & 1u), 1.0f, 900.0f, 0.5f);
    play(3 * RATE);
    CHECK(peak(0, 4800) > 3000, "many at once");
    play(RATE);
    CHECK(peak(now - 4800, 4800) < 60, "and they end");
    ps2_sfx_crash(1, 1.0f, 500.0f, 0.0f);
    fresh();
    play(RATE);
    CHECK(peak(0, RATE) == 0, "none that is left from the last flight");

    fresh();
    ps2_sfx_cloud(0.5f, 1.0f, 0, 1);
    engine(1.0f, 1.0f);
    for (i = 6; i < 20; i++) key(i, FAR, 900 + i, 0.1f, 0.1f);
    for (i = 24; i < 36; i++) key(i, BLAST, 750, 0.15f, 0.15f);
    began = clock();
    play(6 * RATE);
    spent = (double)(clock() - began) / CLOCKS_PER_SEC / 6.0;
    printf("busiest scene: %.2f%% of one processor core, %.0f us for 512 frames\n", 100.0 * spent, 1e6 * spent * 512.0 / RATE);
    CHECK(spent < 0.25, "cheap enough for the audio thread");
    printf(fails ? "%d checks failed\n" : "sound effects: all checks passed\n", fails);
    return fails != 0;
}
