/* AC4's own explosion and smoke (SLUS-20152) are left out where ps2_wreck.c tears an aircraft apart, and its splash and
   its ring of dust where that comes down: what the wreck has takes their place.

   The game keeps up to 64 explosions, 0x40 bytes each.  func_001F09C8 fills one of them, func_001F13D0 puts one on
   the list of what is drawn, once a step.  Some throw out burning fragments, each of them a row of small balls of
   fire: 64 again, 0x1B0 bytes each, filled by func_001F37E0 while the explosion is, drawn by func_001F3D38.  Only the
   drawing is left out: the sound, the points, the shake of the camera and the game's course stay as they are.
   Explosions of targets on the ground, of ships and of missiles that hit nothing are drawn as ever, and so is one that
   an aircraft survives.

   Some of the aircraft that fall, and a player's own, draw a column of dark smoke behind them, for which bit 1 of
   their record's +0x56 is set: from behind it is a grey ball that hides the wreck.  func_0018AC00 adds to it, once a
   step for each.

   func_00196760 begins a splash, a flat white disc, and func_001FC6C0 a ring of dust that spreads on the ground
   around an explosion there.  Weapons have both of them too, and keep them. */
#include "ps2_runtime.h"
#include "ps2_hook.h"
#include "ps2_settings.h"
#include "ps2_wreck.h"

#define GAME_POINTERS 0x4159F0u                 /* the game's gp */
#define GAME_EFFECTS (GAME_POINTERS - 0x533Cu)  /* a pointer; the explosions are 0x30700 bytes on, the fragments 0x31710 */
#define BURST_BYTES 0x40u
#define FRAGMENT_BYTES 0x1B0u
#define FRAGMENTS 64u
#define WAIT 1u                                 /* so many steps after a hit it has told on the aircraft */

enum { DRAWN, OPEN, LEFT_OUT };
static u8 say[PS2_WRECK_BURSTS], say_fragment[FRAGMENTS], from[FRAGMENTS];      /* from: which explosion */
static u8 down[PS2_WRECK_BURSTS];               /* 1: of an aircraft that has come down */
static u32 filling;

static u32 which(u32 at) { return (at - ps2_r32(GAME_EFFECTS) - 0x30700u) / BURST_BYTES; }
static u32 which_fragment(u32 at) { return (at - ps2_r32(GAME_EFFECTS) - 0x31710u) / FRAGMENT_BYTES; }

/* func_001F09C8: which one, where, two directions, what kind.  Those of aircraft are 0x80 to 0x83, with 0x40 for pieces that
   fly around, and 0xB5 or 0xB6 when they hit the ground or the water; there a missile has 0xB4. */
static int filled(ps2_ctx *ctx, void *user) {
    const u32 i = which(ctx->r[4].uw[0]), kind = ctx->r[8].uw[0] & 0xFFu;
    (void)user;
    filling = i;
    if (i >= PS2_WRECK_BURSTS) return 0;
    down[i] = kind == 0xB5u || kind == 0xB6u;
    say[i] = ps2_cfg.scene_wrecks && ((kind & 0xBCu) == 0x80u || down[i]) ? OPEN : DRAWN;
    return 0;
}

/* func_001F13D0: which one, the eye. */
static int shown(ps2_ctx *ctx, void *user) {
    const u32 at = ctx->r[4].uw[0], i = which(at);
    (void)user;
    if (i >= PS2_WRECK_BURSTS) return 0;
    if (say[i] == OPEN) {
        const int takes = ps2_wreck_takes(ps2_ram, (const float *)(ps2_ram + at), down[i]);
        if (takes > 0) say[i] = LEFT_OUT;
        else if (!takes || ps2_r32(at + 0x20u) > WAIT) say[i] = DRAWN;
    }
    return say[i] != DRAWN;
}

/* func_001F37E0: which one, where, its speed.  Only the explosion that is being filled throws out any. */
static int thrown(ps2_ctx *ctx, void *user) {
    const u32 i = which_fragment(ctx->r[4].uw[0]);
    (void)user;
    if (i >= FRAGMENTS) return 0;
    from[i] = (u8)filling;
    say_fragment[i] = filling < PS2_WRECK_BURSTS ? say[filling] : DRAWN;
    return 0;
}

/* func_001F3D38: which one. */
static int fragment_shown(ps2_ctx *ctx, void *user) {
    const u32 i = which_fragment(ctx->r[4].uw[0]);
    (void)user;
    if (i >= FRAGMENTS) return 0;
    if (say_fragment[i] == OPEN) say_fragment[i] = say[from[i]];
    return say_fragment[i] != DRAWN;
}

/* func_0018AC00: which column, or -1 for a new one; the record of the aircraft, its speed, its angles.  Gives back which one. */
static int smokes(ps2_ctx *ctx, void *user) {
    (void)user;
    if (!ps2_cfg.scene_wrecks || !ps2_wreck_torn(ps2_ram, ctx->r[5].uw[0])) return 0;
    ctx->r[2].ud[0] = ctx->r[4].ud[0];
    return 1;
}

/* Whether an aircraft that breaks apart comes down there. */
static int comes_down(u32 place) {
    float at[3];
    u32 k;
    for (k = 0; k < 3u; k++) { const u32 v = ps2_r32(place + 4u * k); memcpy(&at[k], &v, 4); }
    return ps2_cfg.scene_wrecks && ps2_wreck_takes(ps2_ram, at, 1) > 0;
}

/* func_00196760: what falls into the water, where, two directions.  4 is an aircraft. */
static int splashes(ps2_ctx *ctx, void *user) {
    (void)user;
    return ctx->r[4].uw[0] == 4u && comes_down(ctx->r[5].uw[0]);
}

/* func_001FC6C0: where, what kind.  func_001F09C8 calls it for the explosion that is being filled. */
static int dust(ps2_ctx *ctx, void *user) {
    (void)user;
    return ctx->r[31].uw[0] == 0x001F12C8u && filling < PS2_WRECK_BURSTS && down[filling] && comes_down(ctx->r[4].uw[0]);
}

void ps2_hle_wreck_attach(void) {
    static const char who[] = "ac4-wrecks";
    if (ps2_hook_before(0x001F09C8u, filled, NULL, 0, who) <= 0 || ps2_hook_replace(0x001F13D0u, shown, NULL, 0, who) <= 0 ||
        ps2_hook_before(0x001F37E0u, thrown, NULL, 0, who) <= 0 || ps2_hook_replace(0x001F3D38u, fragment_shown, NULL, 0, who) <= 0 ||
        ps2_hook_replace(0x0018AC00u, smokes, NULL, 0, who) <= 0 || ps2_hook_replace(0x00196760u, splashes, NULL, 0, who) <= 0 ||
        ps2_hook_replace(0x001FC6C0u, dust, NULL, 0, who) <= 0)
        ps2_log("wrecks: the game's functions were not found; its own explosions, smoke and splashes are drawn as well");
}
