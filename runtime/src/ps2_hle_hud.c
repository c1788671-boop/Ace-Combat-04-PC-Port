/* AC4's flight display (SLUS-20152), drawn smaller as ps2_hud.h says.

   func_0015EAE0 draws it, one function for each part; func_0010BD68, which calls that, adds the
   radio's captions and the messages.  Here every part draws as it always did, but it gets a note in front
   that says around which point it shrinks, and another behind it that ends this.  A part adds its
   packets to up to four lists that are drawn one after the other, so each of them needs its notes.

   What stands at the picture's edge shrinks towards its corner; the rows of the weapons shrink
   towards the picture of the aircraft below them.  What shows where the nose points shrinks around that
   point, everything beside a target around the target. */
#include "ps2_runtime.h"
#include "ps2_hook.h"
#include "ps2_hud.h"
#include "ps2_settings.h"
#include <math.h>
#include <string.h>

#define GAME_POINTERS 0x4159F0u                 /* the game's gp */
#define GAME_FRAME (GAME_POINTERS - 0x5548u)    /* a pointer; bit 16 of its first word: split screen, +0x38: where the next packet goes */
#define GAME_RULES (GAME_POINTERS - 0x554Cu)    /* a pointer; the byte at +0x25 is 2 while two fight each other */
#define GAME_PIXEL (GAME_POINTERS - 0x7138u)    /* how high a pixel is against its width; 4 bytes before it, for the split screen */
#define GAME_HUD 0x420670u                      /* what the parts share, see corner() */
#define GAME_SHOWN 0x410AA0u                    /* pointers, one for each player; the byte at +0x72 is 0 while the radar shows, not the map */
#define GAME_KEYS 0x29FFC0u                     /* 0x50 bytes for each player; from +0x40 on: which button a key of the flight is */

enum { NONE, LEFT_TOP, RIGHT_TOP, LEFT_LOW, RIGHT_LOW, TOP, MIDDLE, NOSE, LADDER, COURSE, TARGET, WINDOW };

static const struct { u32 fn; u8 where, duel; } parts[] = {     /* in a duel some of them are somewhere else */
    { 0x001633C8u, RIGHT_TOP, LEFT_TOP },       /* TIME */
    { 0x00162958u, LEFT_TOP, LEFT_TOP },        /* PTS */
    { 0x00162D98u, LEFT_TOP, LEFT_TOP },        /* TGT */
    { 0x001630A0u, LEFT_TOP, RIGHT_TOP },       /* what has just been shot down */
    { 0x00167D68u, RIGHT_TOP, RIGHT_TOP },      /* who leads */
    { 0x00163C08u, RIGHT_LOW, RIGHT_LOW },      /* DMG and the picture of the aircraft, which keeps its size: see picture() */
    { 0x00163818u, RIGHT_LOW, RIGHT_LOW },      /* the weapons */
    { 0x00160710u, LEFT_LOW, LEFT_LOW },        /* speed and altitude in a duel */
    { 0x00167758u, TOP, TOP },
    { 0x00160E78u, MIDDLE, MIDDLE }, { 0x00161720u, MIDDLE, MIDDLE },       /* speed and altitude, from outside */
    { 0x00160200u, MIDDLE, MIDDLE },            /* how the aircraft lies, while the pilot looks around */
    { 0x00166588u, MIDDLE, MIDDLE }, { 0x00166A10u, MIDDLE, MIDDLE },       /* the arrow to a target out of sight */
    { 0x0016D348u, MIDDLE, MIDDLE }, { 0x0016D778u, MIDDLE, MIDDLE },       /* CAUTION, STALL and the like */
    { 0x0016DC08u, MIDDLE, MIDDLE },            /* HIT, DESTROYED and the like */
    { 0x0017EA08u, WINDOW, WINDOW },            /* the pause menu with what opens from it, and the menus after a lost mission and at the base */
    { 0x00162030u, LADDER, LADDER },
    { 0x00161BB0u, NOSE, NOSE }, { 0x001609D8u, NOSE, NOSE }, { 0x00161250u, NOSE, NOSE },      /* course, speed, altitude */
    { 0x00160FF8u, NOSE, NOSE }, { 0x00161890u, NOSE, NOSE }, { 0x00160698u, NOSE, NOSE },      /* thrust, climb, the nose itself */
    { 0x00160598u, COURSE, COURSE },            /* where the aircraft is going */
    { 0x00164440u, TARGET, TARGET }, { 0x00164F00u, TARGET, TARGET }, { 0x00164BD8u, TARGET, TARGET }, { 0x00165AB8u, TARGET, TARGET },
};

/* Where a TARGET part has its point: in the register or on the stack of whoever asks for a packet, while it does. */
#define FRAME_OF_TARGET 0x00165E54u
static const struct { u32 caller; u8 reg; u16 off; } points[] = {
    { FRAME_OF_TARGET, 29, 0x10u },             /* a target's frame, and all that is written beside it */
    { 0x00164E00u, 29, 0x00u },                 /* what a missile's seeker looks at */
    { 0x0016481Cu, 29, 0x20u },                 /* where to aim the gun */
    { 0x00165510u, 17, 0x00u }, { 0x00165880u, 29, 0x10u }, { 0x00165A00u, 16, 0x00u },     /* where a bomb will hit */
    { 0x00165448u, 0, 0u }, { 0x001657CCu, 0, 0u },     /* the dashes that lead there join two points of the world */
};

#define LISTS 8
static struct {
    int where, known;           /* the part that is being drawn, and whether its point is known */
    ps2_hud_note note;
    unsigned turn;              /* counts the points */
    struct { u32 list, which; unsigned turn; } noted[LISTS];
    int lists;
    u32 from;                   /* where its packets begin */
    float roll;
} now;

static float rf(u32 a) { ps2_fpr v; v.u = ps2_r32(a); return v.f; }
static int there(u32 a) { return a >= 0x100000u && a < 0x1FFF000u && !(a & 3u); }
static int corner(u32 off) { return ps2_r16(GAME_HUD + off); }      /* sixteenths of a pixel, as the GS counts them */

/* A packet that holds a note. */
static void write_note(u32 at, u32 tag, u32 next, u64 note) {
    ps2_w32(at, tag);
    ps2_w32(at + 4u, next);
    ps2_w32(at + 8u, 0u);
    ps2_w32(at + 12u, 0x50000002u);
    ps2_w64(at + 16u, 0x1000000000008001ull);
    ps2_w64(at + 24u, 0xEu);
    ps2_w64(at + 32u, note);
    ps2_w64(at + 40u, PS2_HUD_NOTE);
}

/* Puts one at the end of a list, as func_001041E8 does with the game's packets: the last one there
   gets to lead to this one, and this one to wherever that led. */
static void leave_note(u32 list, u32 which, u64 note) {
    u32 frame = ps2_r32(GAME_FRAME), at = ps2_r32(frame + 0x38u), tail = ps2_r32(list + 4u) + 4u * which, last = ps2_r32(tail);
    ps2_w32(frame + 0x38u, at + 48u);
    write_note(at, 0x20000002u, ps2_r32(last + 4u), note);
    ps2_w32(last + 4u, at);
    ps2_w32(tail, at);
}

/* The point a part shrinks around.  At the edges it keeps the distance the game has given it. */
static int find_point(int where, int duel) {
    int left = corner(0x1Cu), top = corner(0x1Eu), right = corner(0x20u), low = corner(0x22u), middle = corner(0x14u);
    ps2_hud_note *n = &now.note;
    memset(n, 0, sizeof *n);
    n->size = PS2_HUD_SIZE;
    n->x = n->still = middle;
    n->y = corner(0x16u);
    switch (where) {
    case LEFT_TOP:  n->x = left + (duel ? 0x100 : 0x140); n->y = top + 0x180; n->still = left; break;
    case RIGHT_TOP: n->x = right - (duel ? 0x100 : 0x140); n->y = top + 0x180; n->still = right; break;
    case LEFT_LOW:  n->x = left + 0x100; n->y = low - 0x380; n->still = left; break;
    case RIGHT_LOW: n->x = right - (duel ? 0x100 : 0x1C0); n->y = low - (duel ? 0x100 : 0x500); n->still = right; break;
    case TOP:       n->y = top + 0x1E0; break;
    case NOSE: case LADDER: n->x = n->still = corner(0x24u); n->y = corner(0x26u); break;
    case COURSE: case TARGET: return 0;
    }
    if (ps2_cfg.hud_layout == PS2_HUD_CENTERED && where < TOP) n->still = middle;
    return 1;
}

static void at_point(u32 at) {
    now.note = (ps2_hud_note){ .x = (int)ps2_r32(at), .y = (int)ps2_r32(at + 4u), .still = (int)ps2_r32(at), .size = PS2_HUD_SIZE };
    now.known = 1;
    now.turn++;
}

static int begin(ps2_ctx *ctx, void *user) {
    size_t i = (size_t)user;
    u32 rules = ps2_r32(GAME_RULES);
    int duel = there(rules) && ps2_r8(rules + 0x25u) == 2u;
    now.where = duel ? parts[i].duel : parts[i].where;
    now.known = find_point(now.where, duel);
    now.lists = 0;
    now.turn++;
    now.from = ps2_r32(ps2_r32(GAME_FRAME) + 0x38u);
    now.roll = now.where == LADDER ? rf(ctx->r[6].uw[0] + 0x18u) : 0.0f;
    return 0;
}

/* Before the game adds a packet to a list. */
static int packet(ps2_ctx *ctx, void *user) {
    u32 list = ctx->r[4].uw[0], which = ctx->r[5].uw[0], caller = ctx->r[31].uw[0];
    int i;
    (void)user;
    if (now.where == NONE) return 0;
    if (now.where == COURSE && !now.known) at_point(GAME_HUD);
    if (now.where == TARGET)
        for (i = 0; i < (int)(sizeof points / sizeof *points); i++) {
            if (points[i].caller != caller) continue;
            if (points[i].reg) {
                at_point(ctx->r[points[i].reg].uw[0] + points[i].off);
                now.note.target = caller == FRAME_OF_TARGET;
            }
            else { now.note.placed = 1; now.note.target = 0; now.known = 1; now.turn++; }
        }
    if (!now.known) return 0;
    if (now.where == LADDER) now.turn++;            /* one for each packet, see ladder() */
    for (i = 0; i < now.lists; i++) if (now.noted[i].list == list && now.noted[i].which == which) break;
    if (i == now.lists) {
        if (i == LISTS) return 0;
        now.noted[now.lists++].turn = now.turn - 1u;
        now.noted[i].list = list;
        now.noted[i].which = which;
    }
    if (now.noted[i].turn == now.turn) return 0;
    now.noted[i].turn = now.turn;
    leave_note(list, which, now.where == WINDOW ? PS2_HUD_WINDOW : ps2_hud_write(&now.note));
    return 0;
}

/* The points of one packet: where their x and y are written.  Returns how many. */
typedef struct { u32 x, y; } place;
static int find_places(u32 at, u32 end, place *p, int most, u32 *prim) {
    int n = 0;
    while (at + 16u <= end) {
        u64 tag = ps2_r64(at), regs = ps2_r64(at + 8u);
        u32 nreg = (u32)(tag >> 60) ? (u32)(tag >> 60) : 16u, count = (u32)(tag & 0x7FFFu) * nreg, form = (u32)(tag >> 58) & 3u, i;
        at += 16u;
        if (form == 0u && (tag >> 46 & 1u)) *prim = (u32)(tag >> 47) & 7u;
        if (form > 1u) return n;                    /* a texture */
        for (i = 0; i < count && at < end; i++, at += form ? 8u : 16u) {
            u32 reg = (u32)(regs >> 4u * (i % nreg)) & 15u;
            if (reg == 0u) *prim = ps2_r32(at) & 7u;
            if ((reg == 4u || reg == 5u) && n < most) p[n++] = (place){ at, at + (form ? 2u : 4u) };
        }
        if (form && (count & 1u)) at += 8u;
    }
    return n;
}

/* The pitch ladder shows 5 degrees by a step that has to fit the horizon outside, so it only
   gets narrower; its numbers shrink around themselves.  Steps that no longer
   fit between the ends of the scales beside it are left out. */
static void ladder(u32 from, u32 to) {
    const float reach = 108.5f * PS2_HUD_SIZE;
    int nose[2] = { corner(0x24u), corner(0x26u) };
    float pixel = 1.0f / rf(GAME_PIXEL - (ps2_r32(ps2_r32(GAME_FRAME)) & 0x10000u ? 4u : 0u));
    u32 at, note = 0, n;
    if (!(pixel > 0.1f && pixel < 10.0f)) return;
    for (at = from; at + 16u <= to; at += 16u + 16u * n) {
        place p[32];
        u32 prim = 0;
        int count, i;
        n = ps2_r32(at) & 0xFFFFu;
        if (n == 2u && ps2_r64(at + 40u) == PS2_HUD_NOTE) { note = at + 32u; continue; }
        count = find_places(at + 16u, at + 16u + 16u * n, p, 32, &prim);
        if (note && count > 1) {
            ps2_hud_note mine = now.note;
            float v[2], up = 0.0f;
            mine.size = 1.0f;
            if (prim == 6u) {
                int x0 = 0xFFFF, x1 = 0, y0 = 0xFFFF, y1 = 0, move[2];
                for (i = 0; i < count; i++) {
                    int x = ps2_r16(p[i].x), y = ps2_r16(p[i].y);
                    x0 = x < x0 ? x : x0; x1 = x > x1 ? x : x1;
                    y0 = y < y0 ? y : y0; y1 = y > y1 ? y : y1;
                }
                v[0] = ((float)(x0 + x1) * 0.5f - (float)nose[0]) / 16.0f;
                v[1] = ((float)(y0 + y1) * 0.5f - (float)nose[1]) / 16.0f;
                up = ps2_hud_rung(v, now.roll, pixel, PS2_HUD_SIZE);
                mine.x = nose[0] + (int)lrintf(v[0] * 16.0f);
                mine.y = nose[1] + (int)lrintf(v[1] * 16.0f);
                mine.size = PS2_HUD_SIZE;
                move[0] = mine.x - (x0 + x1) / 2;
                move[1] = mine.y - (y0 + y1) / 2;
                for (i = 0; i < count; i++) {
                    ps2_w16(p[i].x, (u16)(ps2_r16(p[i].x) + move[0]));
                    ps2_w16(p[i].y, (u16)(ps2_r16(p[i].y) + move[1]));
                }
            } else for (i = 0; i < count; i++) {
                float h;
                v[0] = (float)(ps2_r16(p[i].x) - nose[0]) / 16.0f;
                v[1] = (float)(ps2_r16(p[i].y) - nose[1]) / 16.0f;
                h = ps2_hud_rung(v, now.roll, pixel, PS2_HUD_SIZE);
                if (fabsf(h) > fabsf(up)) up = h;
                ps2_w16(p[i].x, (u16)(nose[0] + (int)lrintf(v[0] * 16.0f)));
                ps2_w16(p[i].y, (u16)(nose[1] + (int)lrintf(v[1] * 16.0f)));
            }
            if (fabsf(up) > reach) mine.size = 0.0f;
            ps2_w64(note, ps2_hud_write(&mine));
        }
        note = 0;
    }
}

static int end(ps2_ctx *ctx, void *user) {
    int i;
    (void)ctx; (void)user;
    if (now.where == LADDER && now.lists) ladder(now.from, ps2_r32(ps2_r32(GAME_FRAME) + 0x38u));
    now.where = NONE;
    for (i = 0; i < now.lists; i++) leave_note(now.noted[i].list, now.noted[i].which, 0);
    now.lists = 0;
    return 0;
}

/* The picture of the aircraft below DMG begins with a call for its texture. */
static int picture(ps2_ctx *ctx, void *user) {
    if (now.where == RIGHT_LOW) end(ctx, user);
    return 0;
}

/* func_0015FEE0(list, which, x, y, column, row, width, height) draws a sign out of the HUD's font.  The red
   TGT beside a target is 26 columns wide and taken from column 104 on, but the word stands in 110 to 132: its last
   letter lost an arm and it read TG1.  From 107 on all of it is there, and it ends right before the
   target's frame, as FRND does. */
#define TARGET_SIGN 0x00166418u                 /* who asks for it: func_00165AB8 */
static int sign(ps2_ctx *ctx, void *user) {
    (void)user;
    if (ctx->r[31].uw[0] == TARGET_SIGN && ctx->r[8].uw[0] == 104u * 16u) ctx->r[8].ud[0] = 107u * 16u;
    return 0;
}

/* func_002512B8 gets the place its packets go to and returns where they end. */
static u32 words_at;
static int words(ps2_ctx *ctx, void *user) {
    (void)user;
    find_point(TOP, 0);
    words_at = ctx->r[4].uw[0];
    write_note(words_at, 0x10000002u, 0u, ps2_hud_write(&now.note));
    ctx->r[4].ud[0] = words_at + 48u;
    return 0;
}
static int words_end(ps2_ctx *ctx, void *user) {
    u32 to = ctx->r[2].uw[0];
    (void)user;
    if (to <= words_at + 48u) { ctx->r[2].ud[0] = words_at; return 0; }     /* nobody speaks */
    write_note(to, 0x10000002u, 0u, 0);
    ctx->r[2].ud[0] = to + 48u;
    return 0;
}

/* The map.  The PlayStation 2's buttons feel how hard they are pressed: while Square is held func_0015EAE0 shows the
   map in place of the radar, a quarter of it around the aircraft, harder half of it, hardest all of it.  Other
   controllers and the keyboard only know pressed or not, so there was nothing between the radar and the whole map.
   Now each press goes one step on, and that stays: the radar, the quarter, the whole map, the radar again.  Two who
   fight each other see their speed and altitude first, then the radar, then half the map: the game asks for those
   with the same three.  How hard the buttons are pressed is read anew for every picture, so nothing else sees what is
   written here. */
#define MAP_KEY 13u
static int map_button(ps2_ctx *ctx, void *user) {
    static const u8 hard[] = { 0u, 0x40u, 0xFFu };
    static struct { int step, down; } maps[2];
    u32 n = ctx->r[5].uw[0], frame = ps2_r32(GAME_FRAME), pad, shown, button;
    int down;
    (void)user;
    if (n > 1u || !there(frame) || !there(shown = ps2_r32(GAME_SHOWN + 4u * n))) return 0;
    pad = frame + 0x210u + 0x50u * n;
    if (ps2_r32(pad) - 5u > 1u) return 0;                       /* it has no buttons that feel */
    button = ps2_r8(GAME_KEYS + 0x50u * n + 0x40u + MAP_KEY);
    down = button < 32u && (ps2_r32(pad + 4u) >> button & 1u);
    if (!ps2_r8(shown + 0x72u)) maps[n].step = 0;               /* a mission begins with the radar */
    if (down && !maps[n].down && !(ps2_r32(frame) & 0x100u))    /* not in the pause menu */
        maps[n].step = (maps[n].step + 1) % (int)sizeof hard;
    maps[n].down = down;
    ps2_w8(frame + 0x2D0u + 0x20u * n + 0x10u + MAP_KEY, hard[maps[n].step]);
    return 0;
}

void ps2_hle_hud_attach(void) {
    static const char who[] = "ac4-hud";
    int ok = ps2_hook_before(0x001041E8u, packet, NULL, 0, who) > 0 && ps2_hook_before(0x00104250u, packet, NULL, 0, who) > 0
          && ps2_hook_before(0x00104338u, picture, NULL, 0, who) > 0 && ps2_hook_before(0x0015FEE0u, sign, NULL, 0, who) > 0
          && ps2_hook_before(0x002512B8u, words, NULL, 0, who) > 0 && ps2_hook_after(0x002512B8u, words_end, NULL, 0, who) > 0
          && ps2_hook_before(0x0015EAE0u, map_button, NULL, 0, who) > 0;
    for (size_t i = 0; i < sizeof parts / sizeof *parts; i++)
        ok = ok && ps2_hook_before(parts[i].fn, begin, (void *)i, 0, who) > 0 && ps2_hook_after(parts[i].fn, end, NULL, 0, who) > 0;
    if (!ok) ps2_log("hud: the game's functions were not found; its flight display keeps its size");
}
