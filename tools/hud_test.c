/* Checks the smaller flight display without the game: the sums (ps2_hud.c), and the notes that
   ps2_hle_hud.c leaves in draw lists, which are made up here the way the game makes them. */
#include "../runtime/src/ps2_hle_hud.c"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static int wrong;
#define CHECK(x, ...) do { if (!(x)) { if (wrong++ < 12) { printf(__VA_ARGS__); putchar('\n'); } } } while (0)
static int near(double a, double b) { return fabs(a - b) < 0.02; }

/* ---- what the port provides ---- */
u8 *ps2_pt[PS2_PT_ENTRIES], *ps2_ram;
u32 ps2_watch_addr, ps2_watch_last;
ps2_settings ps2_cfg;
void ps2_watch_hit(u32 a, u64 v, int w) { (void)a; (void)v; (void)w; }
u8 ps2_mmio_r8(u32 a) { (void)a; wrong++; return 0; }
u16 ps2_mmio_r16(u32 a) { (void)a; wrong++; return 0; }
u32 ps2_mmio_r32(u32 a) { (void)a; wrong++; return 0; }
u64 ps2_mmio_r64(u32 a) { (void)a; wrong++; return 0; }
void ps2_mmio_w8(u32 a, u8 v) { (void)a; (void)v; wrong++; }
void ps2_mmio_w16(u32 a, u16 v) { (void)a; (void)v; wrong++; }
void ps2_mmio_w32(u32 a, u32 v) { (void)a; (void)v; wrong++; }
void ps2_mmio_w64(u32 a, u64 v) { (void)a; (void)v; wrong++; }
void ps2_log(const char *f, ...) { (void)f; }

static struct { u32 fn; ps2_hook_fn run; void *user; int after; } hooks[96];
static int nhooks;
static int hook(u32 fn, ps2_hook_fn run, void *user, int after) { hooks[nhooks].fn = fn; hooks[nhooks].run = run; hooks[nhooks].user = user; hooks[nhooks].after = after; return ++nhooks; }
int ps2_hook_before(u32 fn, ps2_hook_fn run, void *user, int p, const char *who) { (void)p; (void)who; return hook(fn, run, user, 0); }
int ps2_hook_after(u32 fn, ps2_hook_fn run, void *user, int p, const char *who) { (void)p; (void)who; return hook(fn, run, user, 1); }

/* ---- a little of the game ---- */
enum { FRAME = 0x200000, RULES = 0x201000, LIST = 0x210000, HEADS = 0x211000, TAILS = 0x212000, PACKETS = 0x300000, STACK = 0x1F0000, SHARED = 0x220000 };
static ps2_ctx c;
static void call(u32 fn, int after) { for (int i = 0; i < nhooks; i++) if (hooks[i].fn == fn && hooks[i].after == after) hooks[i].run(&c, hooks[i].user); }
static void wf(u32 a, float v) { ps2_fpr x; x.f = v; ps2_w32(a, x.u); }

static void fresh(void) {
    static const u16 shared[] = { 0x8000, 0x8000, 0, 0, 0x7100, 0x7300, 0x8F00, 0x8D00, 0x8000, 0x7F00 };   /* from +0x14: middle, -, left, top, right, low, nose */
    memset(ps2_ram, 0, 0x2000000);
    memset(&c, 0, sizeof c);
    ps2_w32(GAME_FRAME, FRAME);
    ps2_w32(GAME_RULES, RULES);
    ps2_w32(FRAME + 0x38, PACKETS);
    ps2_w32(LIST + 4, TAILS);
    for (int i = 0; i < 4; i++) { ps2_w32(HEADS + 16 * i + 4, 0xE0D0 + i); ps2_w32(TAILS + 4 * i, HEADS + 16 * i); }
    for (int i = 0; i < 2; i++) ps2_w16(GAME_HUD + 0x14 + 2 * i, shared[i]);
    for (int i = 0; i < 6; i++) ps2_w16(GAME_HUD + 0x1C + 2 * i, shared[4 + i]);
    wf(GAME_PIXEL, 0.8571f);
    c.r[29].ud[0] = STACK;
    ps2_cfg.hud_layout = PS2_HUD_EDGES;
}

/* The game adds a packet of so many quadwords to a list; returns where its contents begin. */
static u32 add(u32 which, u32 n, u32 caller) {
    u32 at, last;
    c.r[4].ud[0] = LIST; c.r[5].ud[0] = which; c.r[6].ud[0] = n; c.r[31].ud[0] = caller;
    call(0x001041E8, 0);
    at = ps2_r32(FRAME + 0x38); last = ps2_r32(TAILS + 4 * which);
    ps2_w32(FRAME + 0x38, at + 16 * (n + 1));
    ps2_w32(at, 0x20000000u | n);
    ps2_w32(at + 4, ps2_r32(last + 4));
    ps2_w32(last + 4, at);
    ps2_w32(TAILS + 4 * which, at);
    return at + 16;
}

/* Which note holds for the packets of a list, in order; NULL-size entries are packets without one. */
typedef struct { u32 at; int noted, window; ps2_hud_note n; } drawn;
static int walk(u32 which, drawn *d, int *open) {
    int count = 0, steps = 0, window = 0;
    ps2_hud_note n;
    *open = 0;
    for (u32 at = ps2_r32(HEADS + 16 * which + 4); (at >> 4 != 0xE0D) && steps < 200; at = ps2_r32(at + 4), steps++) {
        CHECK(at >= PACKETS && at < ps2_r32(FRAME + 0x38), "the list leads out of its packets");
        if ((ps2_r32(at) & 0xFFFF) == 2 && ps2_r64(at + 40) == PS2_HUD_NOTE) {
            CHECK(ps2_r32(at + 12) == 0x50000002 && ps2_r64(at + 16) == 0x1000000000008001ull && ps2_r64(at + 24) == 0xE, "a note is one write to a register");
            *open = ps2_hud_read(ps2_r64(at + 32), &n);
            window = ps2_r64(at + 32) == PS2_HUD_WINDOW;
        } else { d[count].at = at + 16; d[count].noted = *open; d[count].window = window; if (*open) d[count].n = n; count++; }
    }
    CHECK(steps < 200, "the list goes round in circles");
    CHECK(!window, "a window is not closed");
    return count;
}

static void sums(void) {
    ps2_hud_note n = { .x = 0x7100 + 0x140, .y = 0x7480, .still = 0x7100, .size = PS2_HUD_SIZE }, m;
    float s[2], o[2], q[4][2], p[2];
    CHECK(ps2_hud_read(ps2_hud_write(&n), &m) && m.x == n.x && m.y == n.y && m.still == n.still && near(m.size, n.size) && !m.placed && !m.target, "a note is read as it was written");
    n.target = 1;
    CHECK(ps2_hud_read(ps2_hud_write(&n), &m) && m.x == n.x && m.y == n.y && m.still == n.still && near(m.size, n.size) && !m.placed && m.target, "and so is one at a target");
    n.target = 0;
    CHECK(!ps2_hud_read(0, &m) && !ps2_hud_read(0x0123456789ABCDEFull, &m), "anything else is none");
    /* GS offset 0x7000: the point is at pixel 36.5, 72.5 of the frame, the picture's edge at 16.5 */
    ps2_hud_fit(&n, 1792, 1792, 1, s, o);
    CHECK(near(36.5 * s[0] + o[0], 36.5) && near(72.5 * s[1] + o[1], 72.5) && near(s[0], 0.72) && near(s[1], 0.72), "its point keeps its place, the rest comes closer");
    ps2_hud_fit(&n, 1792, 1792, 0.75f, s, o);
    CHECK(near(16.5 + (36.5 - 16.5) * 0.75, 36.5 * s[0] + o[0]) && near(s[0], 0.54) && near(s[1], 0.72), "in a wide picture it keeps its shape and its side");
    n.placed = 1; ps2_hud_fit(&n, 1792, 1792, 0.75f, s, o);
    CHECK(s[0] == 1 && s[1] == 1 && o[0] == 0 && o[1] == 0, "what is already in its place stays there");

    for (int turn = 0; turn < 360; turn += 15) {        /* a line is one row thick, whichever way it runs */
        double w = turn * 0.017453292519943, pixel = 1.5556;
        float a[2] = { 100, 100 }, b[2] = { (float)(100 + 60 * cos(w) / pixel), (float)(100 + 60 * sin(w)) };
        ps2_hud_line(a, b, (float)pixel, q);
        CHECK(near(hypot((q[0][0] - q[1][0]) * pixel, q[0][1] - q[1][1]), 1) && near(hypot((q[2][0] - q[3][0]) * pixel, q[2][1] - q[3][1]), 1), "at %d degrees a line is not one row thick", turn);
        CHECK(near(hypot((q[0][0] - q[3][0]) * pixel, q[0][1] - q[3][1]), 60), "at %d degrees a line is not as long as it should be", turn);
        CHECK(near((q[2][0] + q[3][0]) / 2 - b[0], -0.5 * cos(w) / pixel) && near((q[2][1] + q[3][1]) / 2 - b[1], -0.5 * sin(w)), "at %d degrees it does not end where the next begins", turn);
    }
    {   float a[2] = { 7, 7 }; ps2_hud_line(a, a, 1, q); CHECK(isfinite(q[0][0]) && near(q[0][1] - q[1][1], 1), "a line without length breaks"); }

    for (int roll = -80; roll <= 80; roll += 40) {      /* a step 40 rows above the nose, 30 pixels to its side */
        float r = (float)(roll * 0.017453292519943), pixel = 1.1667f, x = 30, y = -40;
        p[0] = (x * cosf(r) + y * sinf(r)) / pixel; p[1] = -x * sinf(r) + y * cosf(r);
        CHECK(near(ps2_hud_rung(p, r, pixel, 0.72f), -40), "a step has moved up or down");
        x = p[0] * pixel; y = p[1];
        CHECK(near(x * cosf(r) - y * sinf(r), 21.6) && near(x * sinf(r) + y * cosf(r), -40), "a step gets shorter and stays on the horizon");
    }
}

static void lists(void) {
    drawn d[64];
    int n, open;
    u32 at;
    fresh(); add(0, 3, 0);
    call(0x001633C8, 0); add(0, 3, 0); add(1, 5, 0); add(0, 2, 0); call(0x001633C8, 1);
    add(0, 4, 0); add(1, 4, 0); add(2, 4, 0);
    n = walk(0, d, &open);
    CHECK(n == 4 && !open && !d[0].noted && d[1].noted && d[2].noted && !d[3].noted, "the time is noted, nothing before or after it");
    CHECK(d[1].n.x == 0x8F00 - 0x140 && d[1].n.y == 0x7300 + 0x180 && d[1].n.still == 0x8F00 && !d[1].n.placed, "it shrinks towards the right upper corner");
    n = walk(1, d, &open);
    CHECK(n == 2 && !open && d[0].noted && !d[1].noted, "in each list it draws into");
    CHECK(walk(2, d, &open) == 1 && !d[0].noted, "and in no other");
    ps2_w8(RULES + 0x25, 2);
    call(0x001633C8, 0); add(3, 3, 0); call(0x001633C8, 1); walk(3, d, &open);
    CHECK(d[0].n.x == 0x7100 + 0x100 && d[0].n.still == 0x7100, "in a duel it stands on the left");
    ps2_w8(RULES + 0x25, 0);

    fresh(); ps2_cfg.hud_layout = PS2_HUD_CENTERED;
    call(0x00162958, 0); add(0, 3, 0); call(0x00162958, 1); walk(0, d, &open);
    CHECK(d[0].n.still == 0x8000 && d[0].n.x == 0x7100 + 0x140, "with everything drawn towards the middle it goes there");

    fresh();                            /* the weapons shrink, the picture of the aircraft below them does not */
    call(0x00163C08, 0); add(0, 3, 0); call(0x00104338, 0); add(0, 6, 0); call(0x00163C08, 1);
    n = walk(0, d, &open);
    CHECK(n == 2 && !open && d[0].noted && !d[1].noted, "the picture of the aircraft keeps its size");

    fresh();                            /* the pause menu is a window: marked from its first piece to its last, and otherwise as the game draws it */
    add(1, 3, 0); call(0x0017EA08, 0); add(1, 6, 0); add(1, 2, 0); add(2, 2, 0); call(0x0017EA08, 1); add(1, 4, 0);
    n = walk(1, d, &open);
    CHECK(n == 4 && !d[0].window && d[1].window && d[2].window && !d[3].window, "the pause menu is not marked, or something beside it is");
    CHECK(!d[1].noted && !d[2].noted, "the pause menu is taken for a part of the flight display");
    n = walk(2, d, &open);
    CHECK(n == 1 && d[0].window, "the pause menu is not marked in each list it draws into");

    fresh();                            /* two targets, one after the other, and the dashes of the bomb sight */
    call(0x00165AB8, 0);
    add(0, 3, 0x1234);
    ps2_w32(STACK + 0x10, 0x7654); ps2_w32(STACK + 0x14, 0x7321); add(0, 3, 0x00165E54); add(0, 3, 0x1234);
    ps2_w32(STACK + 0x10, 0x8111); ps2_w32(STACK + 0x14, 0x8222); add(0, 3, 0x00165E54);
    add(0, 3, 0x00165448);
    call(0x00165AB8, 1);
    n = walk(0, d, &open);
    CHECK(n == 5 && !open && !d[0].noted && d[1].n.x == 0x7654 && d[1].n.y == 0x7321 && d[2].n.x == 0x7654 && d[3].n.x == 0x8111 && d[3].n.y == 0x8222, "everything beside a target shrinks around it");
    CHECK(!d[3].n.placed && d[4].noted && d[4].n.placed, "a line between two points of the world stays");
    CHECK(d[1].n.target && d[2].n.target && d[3].n.target && !d[4].n.target, "a target is not marked as one, or something else is");

    fresh();                            /* the ladder: a step close to the nose, its number, a step far above */
    c.r[6].ud[0] = SHARED; wf(SHARED + 0x18, 0);
    call(0x00162030, 0);
    at = add(0, 4, 0);                  /* a line of two points, packed, from 40 to 60 pixels right of the nose, 20 rows up */
    ps2_w64(at, 0x20A0C00000008001ull); ps2_w64(at + 8, 0x51); ps2_w64(at, 0x3000000000000001ull | 1ull << 46 | 1ull << 47); ps2_w64(at + 8, 0x551);
    ps2_w32(at + 32, 0x8000 + 40 * 16); ps2_w32(at + 36, 0x7F00 - 20 * 16); ps2_w32(at + 48, 0x8000 + 60 * 16); ps2_w32(at + 52, 0x7F00 - 20 * 16);
    at = add(0, 4, 0);                  /* a sprite 10 wide and 8 high around 70, 20 */
    ps2_w64(at, 0x3000000000000001ull | 1ull << 46 | 6ull << 47); ps2_w64(at + 8, 0x551);
    ps2_w32(at + 32, 0x8000 + 65 * 16); ps2_w32(at + 36, 0x7F00 - 24 * 16); ps2_w32(at + 48, 0x8000 + 75 * 16); ps2_w32(at + 52, 0x7F00 - 16 * 16);
    at = add(0, 4, 0);
    ps2_w64(at, 0x3000000000000001ull | 1ull << 46 | 1ull << 47); ps2_w64(at + 8, 0x551);
    ps2_w32(at + 32, 0x8000 + 40 * 16); ps2_w32(at + 36, 0x7F00 - 90 * 16); ps2_w32(at + 48, 0x8000 + 60 * 16); ps2_w32(at + 52, 0x7F00 - 90 * 16);
    call(0x00162030, 1);
    n = walk(0, d, &open);
    CHECK(n == 3 && !open && d[0].noted && d[1].noted && d[2].noted, "each step has a note of its own");
    CHECK(near(d[0].n.size, 1) && abs((int)ps2_r32(d[0].at + 32) - (0x8000 + 461)) <= 1 && ps2_r32(d[0].at + 36) == 0x7F00 - 320, "a step comes in and stays as high");
    CHECK(near(d[1].n.size, PS2_HUD_SIZE) && abs(d[1].n.x - (0x8000 + 806)) <= 1 && d[1].n.y == 0x7F00 - 320, "its number shrinks around itself");
    CHECK(ps2_r32(d[1].at + 48) - ps2_r32(d[1].at + 32) == 160 && abs((int)(ps2_r32(d[1].at + 32) + ps2_r32(d[1].at + 48)) / 2 - d[1].n.x) <= 1, "and moves in with it");
    CHECK(d[2].n.size == 0, "a step above the ends of the scales is left out");

    fresh();                            /* the radio's captions are written to a place of their own */
    c.r[4].ud[0] = 0x400000; call(0x002512B8, 0);
    CHECK(c.r[4].uw[0] == 0x400030 && ps2_r64(0x400028) == PS2_HUD_NOTE, "a caption has its note in front");
    c.r[2].ud[0] = 0x400030; call(0x002512B8, 1);
    CHECK(c.r[2].uw[0] == 0x400000, "nobody speaks, nothing is drawn");
    c.r[4].ud[0] = 0x400000; call(0x002512B8, 0); c.r[2].ud[0] = 0x400430; call(0x002512B8, 1);
    CHECK(c.r[2].uw[0] == 0x400460 && ps2_r64(0x400450) == 0 && ps2_r64(0x400458) == PS2_HUD_NOTE, "and behind it one that ends this");
}

/* The font's TGT stands in the columns 110 to 132. */
static u32 taken(u32 caller, u32 from) { c.r[31].ud[0] = caller; c.r[8].ud[0] = from * 16u; call(0x0015FEE0, 0); return c.r[8].uw[0] / 16u; }
static void signs(void) {
    fresh();
    CHECK(taken(0x166418, 104) <= 110 && taken(0x166418, 104) + 26 >= 133, "the sign TGT is cut off");
    CHECK(taken(0x166488, 190) == 190 && taken(0x162E74, 36) == 36 && taken(0x16086C, 104) == 104, "another sign is taken from the wrong place");
}

int main(void) {
    ps2_ram = calloc(1, 0x2000000);
    if (!ps2_ram) return 1;
    for (u32 i = 0; i < 0x2000000u >> PS2_PAGE_BITS; i++) ps2_pt[i] = ps2_ram + (i << PS2_PAGE_BITS);
    ps2_hle_hud_attach();
    sums();
    lists();
    signs();
    if (wrong) { printf("%d checks of the flight display failed\n", wrong); return 1; }
    puts("PASS: the flight display is as small as it should be, each part around its own point, and nothing else is touched");
    return 0;
}
