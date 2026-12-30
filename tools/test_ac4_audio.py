"""Run the real AC4 streaming implementation against synthetic ADPCM blocks.

The second half plays whole tunes with a model of the game's side: the music
manager (0021F448, 0021EDB8, 0021E8F0) and its disc queue (00214350).  Every
ADPCM block has a number of its own, so a hole, a repeat or a jump shows."""
from pathlib import Path
import subprocess
import tempfile
from test_support import compiler_environment

root = Path(__file__).resolve().parents[1]
source = (root / 'runtime/src/ps2_hle_ac4.c').read_text(encoding='utf-8')
start = source.index('#define VAG_CHANNELS')
end = source.index('void ps2_ac4_services_register(', start)
prelude = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
typedef uint8_t u8; typedef uint32_t u32; typedef uint64_t u64;
typedef int16_t s16; typedef int64_t s64;
typedef struct { int unused; } ps2_ctx;
#define PS2_IOP_RAM_SIZE (2u << 20)
#define PS2_IOP_RAM_BASE 0x1c000000u
static u8 ram[PS2_IOP_RAM_SIZE];
static u32 ee[256];         /* the game's memory, 4 bytes an entry */
static s16 gains[48][2];
static int device = 1;
static void ps2_log(const char *fmt, ...) { (void)fmt; }
static u32 ps2_r32(u32 a) { return ee[a / 4u]; }
static void ps2_w32(u32 a, u32 v) { ee[a / 4u] = v; }
static void zero(u32 a, int n) { memset(ee + a / 4u, 0, (size_t)n); }
static u32 ps2_iop_alloc(u32 n) { (void)n; return 0x40000u; }
static int ps2_audio_running(void) { return device; }
static void ps2_get_mem(void *out, u32 addr, u32 size) {
    memcpy(out, ram + (addr & (PS2_IOP_RAM_SIZE-1)), size);
}
static void ps2_spu2_decode_block(const u8 *blk, s16 *out, int *s1, int *s2, u32 *hdr) {
    /* The decoder is tested by itself: here a block sounds as its number. */
    (void)s1; (void)s2; (void)hdr;
    for (int i=0; i<28; i++) out[i] = (s16)(blk[2] | blk[3] << 8);
}
static void ps2_spu2_voice_volume(u32 i, s16 *l, s16 *r) {
    *l=gains[i][0]; *r=gains[i][1];
}
'''
test = r'''
enum { SEND = 0x40, RECV = 0x200 };
static void number(u32 addr, int n) { ram[addr+2] = (u8)n; ram[addr+3] = (u8)(n >> 8); }
static void rpc(u32 mask, u32 count, const u32 *commands) {
    ee[SEND/4] = count; ee[SEND/4+1] = mask;
    if (count) memcpy(ee + SEND/4 + 2, commands, 20u * count);
    vag_rpc(NULL, 1, SEND, 8 + 20 * (int)count, RECV, 52);
}
static void reset(void) {
    ee[SEND/4]=0; ee[SEND/4+1]=2; ee[SEND/4+2]=4; ee[SEND/4+3]=5;   /* the voices */
    vag_rpc(NULL, 0, SEND, 16, RECV, 52);
    vag_underruns = 0;
}

/* The game: one channel of its music manager and the disc behind it. */
typedef struct { int blocks_a_voice, first, then; } tune;   /* `then`: the tune after it, -1 for none */
static tune tunes[3];
static struct { int id, busy, tune, block; u32 ee, addr, size; } disc[64];
static int asked, done, disc_ticks;
static int disc_read(int t, int block, u32 channel, u32 addr, u32 size) {
    asked++;
    disc[asked % 64].id = asked; disc[asked % 64].busy = disc_ticks; disc[asked % 64].tune = t;
    disc[asked % 64].block = block; disc[asked % 64].ee = channel;
    disc[asked % 64].addr = addr; disc[asked % 64].size = size;
    return asked;
}
static void disc_tick(void) {
    int i = (done + 1) % 64;
    if (done == asked) return;
    if (disc[i].busy-- > 1) return;
    if (disc[i].busy == 0) {            /* it lands; the queue sees that a tick later */
        int nch = disc[i].ee < 2 ? 2 : 1, each = (int)disc[i].size / nch / 16;
        tune *t = &tunes[disc[i].tune];
        for (int b = 0; b < each; b++) {
            int n = disc[i].block * each + b;
            u32 off = (u32)b * 16u;
            for (int v = 0; v < nch; v++)
                number(disc[i].addr + off / 2048u * 2048u * (u32)nch + (u32)v * 2048u + off % 2048u,
                       n < t->blocks_a_voice ? t->first + n : 30000);
        }
        ps2_ac4_iop_fill(disc[i].addr, disc[i].size);
        return;
    }
    done++;
}
typedef struct {
    u32 ee, room;
    int next, before, tune, then, status, ending, asked, preparing, skip, chained, sent, total, open;
} manager;
static u32 buffer_of(manager *m, int k) {
    u32 room; u32 a = vag_buffer(m->ee, (u32)k, &room); m->room = room; return a;
}
/* How many blocks of a tune the game reads.  Where it begins one it rounds the sectors down, later on up: so of a tune that is less
   than a sector longer than the first buffer that rest is never read. */
static int heard(int t, u32 channel) {
    u32 room;
    int nch = channel < 2 ? 2 : 1, all = tunes[t].blocks_a_voice * nch * 16 / 2048;
    vag_buffer(channel, 0, &room);
    return (int)room / 2048 < all || tunes[t].blocks_a_voice * nch * 16 <= (int)room ? tunes[t].blocks_a_voice : (int)room / nch / 16;
}
static int prepare(manager *m, int t, u32 *mask, u32 *cmd, u32 *count) {     /* 0021EDB8 */
    if (!m->preparing) {
        int k = m->skip ? (m->next + 1) % 3 : m->next;
        u32 a = buffer_of(m, k);
        int each = (int)m->room / (m->ee < 2 ? 2 : 1) / 16;
        m->tune = t; m->total = (tunes[t].blocks_a_voice + each - 1) / each;
        m->status = tunes[t].then < 0 ? 2 : 0x80;
        m->asked = disc_read(t, 0, m->ee, a, m->room);
        m->sent = 1; m->open = 1;
        if (heard(t, m->ee) <= each) { m->open = 0; m->status = 8; }
        *mask &= ~(1u << m->ee);
        m->preparing = 1;
        return 0;
    }
    if (done < m->asked) return 0;
    *mask |= 1u << m->ee;
    {
        u32 *c = cmd + 5u * (*count)++;
        c[0] = m->status == 8 ? 2 : 1; c[1] = m->ee; c[2] = (u32)tunes[m->tune].blocks_a_voice * 16u;
        c[3] = m->ee < 2 ? 2 : 1; c[4] = 4096;
        m->status = m->status == 8 ? 0x40 : 0x20;
    }
    m->preparing = 0; m->then = -1;
    return 1;
}
static void manage(manager *m, int *start) {        /* 0021FE60, once a frame of the game */
    static u32 mask;
    u32 cmd[5 * 8], count = 0, i = (u32)vag_iop(m->ee);
    int status = (int)ee[RECV/4 + 5 + i];
    if (*start >= 0) {
        if (!m->preparing) m->skip = 0;
        if (prepare(m, *start, &mask, cmd, &count)) *start = -1;
    }
    m->next = (int)ee[RECV/4 + 9 + i];
    if (m->next != m->before) {                     /* 0021F448 */
        if (m->status == 0x20 && m->open) {
            if (m->skip) m->skip = 0;
            else {
                u32 a = buffer_of(m, m->next);
                m->asked = disc_read(m->tune, m->sent++, m->ee, a, m->room);
                if (m->sent >= m->total) {
                    u32 *c = cmd + 5u * count++;
                    c[0] = 4; c[1] = m->ee; c[2] = c[3] = c[4] = 0;
                    m->status = 0x40; m->open = 0;
                }
            }
        }
        if (m->status & 0xD8) {
            m->then = (m->ending & 1) && !m->chained ? -1 : tunes[m->tune].then;
            if (m->then >= 0) { m->status = 0x80; m->chained = 1; m->skip = 1; } else m->ending |= 1;
        }
    }
    if (m->ending && (status & 1)) {
        m->ending = m->skip = m->preparing = m->chained = 0; m->status = 1; m->then = -1;
    }
    m->before = m->next;
    if (m->chained && m->then >= 0 && prepare(m, m->then, &mask, cmd, &count)) {
        m->chained = 0;
        if (m->ending & 1) m->status |= 0x40;
    }
    if (done < m->asked) mask &= ~(1u << m->ee); else mask |= 1u << m->ee;      /* 0021E8F0 */
    for (u32 k = 0; k < 6; k++) if (k != m->ee) mask |= 1u << k;
    rpc(mask, count, cmd);
}

/* Plays tune 0 on a channel; returns the samples that were silent between its first and last. */
static long play(u32 channel, int samples_a_tick, int ticks_to_read, double seconds, const int *order, int parts) {
    static s16 out[2 * 480];
    manager m = { .ee = channel, .before = 2, .then = -1, .status = 1 };
    int start = -1, part = 0, want = 0, within = 0;
    long holes = 0, silent = 0;
    asked = done = 0; disc_ticks = ticks_to_read;
    reset();
    for (int i = 0; i < 48; i++) gains[i][0] = gains[i][1] = 0;
    gains[24 + (channel < 2 ? 2 * channel : channel)][0] = 32767;
    for (int i = 0; i < 3; i++) manage(&m, &start);     /* it has run for a while */
    start = 0;
    for (long t = 0; t < (long)(seconds * 48000); t += 160) {
        if (t % samples_a_tick == 0) { manage(&m, &start); disc_tick(); }
        if (t % 480) continue;
        memset(out, 0, sizeof out);
        vag_run(out, 480);
        for (int k = 0; k < 480; k++) {
            int n = out[2 * k] ? out[2 * k] + 1 : 0;        /* 32767/32768 of it, rounded down */
            if (!n) { silent++; continue; }
            if (!want) { want = tunes[order[0]].first; silent = 0; }
            holes += silent; silent = 0;
            if (within == 28) {
                within = 0;
                if (++want == tunes[order[part]].first + heard(order[part], channel)) {
                    assert(++part < parts);
                    want = tunes[order[part]].first;
                }
            }
            if (n != want) { printf("part %d: block %d sounds instead of %d at %.3f s\n", part, n, want, t / 48000.0); exit(1); }
            within++;
        }
    }
    if (part != parts - 1 || want != tunes[order[part]].first + heard(order[part], channel) - 1) {
        printf("it ended in part %d at block %d\n", part, want); exit(1);
    }
    if (m.status != 1) { printf("the game waits for the end of part %d for ever\n", part); exit(1); }
    return holes;
}

int main(void) {
    s16 out[60] = {0};
    u32 addr;
    ram[0] = 0;
    reset();
    assert(vag_base == 0x40000 && ee[RECV/4] == 0x40000 && ee[RECV/4+9] == 1);
    addr = vag_base + 0x180 + 0x20000;      /* the first block goes into buffer 1 */
    gains[24][0] = gains[24][1] = 16384;    /* half-volume mono */
    number(addr, 8192);
    ps2_ac4_iop_fill(addr,16);
    vag_begin(0,16,1,4096);
    assert(vag[0].cur == 1 && vag[0].next == 2);
    vag_run(out,28);
    for (int i=0; i<56; i++) assert(!out[i]);       /* silent until the mask says play */
    vag_mask(1);
    vag_run(out,28);
    assert(vag[0].status == VAG_ST_PLAY);
    for (int i=1; i<28; i++) assert(out[2*i] == 4096 && out[2*i+1] == 4096);
    vag_run(out+56,1);
    assert(vag[0].status == VAG_ST_IDLE && vag[0].finished == 16 && vag[0].next == 0);
    /* Stereo voices have independent pan/volume, including complete mute. */
    reset();
    number(addr, 4096); number(addr + 2048, 8192);
    gains[24][0]=16384; gains[24][1]=0;
    gains[25][0]=0; gains[25][1]=8192;
    ps2_ac4_iop_fill(addr,4096);
    vag_begin(0,2048,2,4096); vag_mask(1);
    memset(out,0,sizeof out);
    vag_run(out,3);
    assert(out[2]==2048 && out[3]==2048);
    memset(gains,0,sizeof gains);
    memset(out,0,sizeof out);
    vag_run(out,3);
    for (int i=0;i<6;i++) assert(out[i]==0);
    /* Sound banks are read through the same memory: only a whole block in its
       place can be played, and what overwrites a part of one spoils it. */
    reset();
    addr = vag_base + 0x180 + 0x60000 + 0x20000;    /* EE channel 1, buffer 1 */
    ps2_ac4_iop_fill(addr, 0x20000); assert(vag_full[1][1]);
    ps2_ac4_iop_fill(addr, 196608); assert(!vag_full[1][1] && !vag_full[1][2]);
    ps2_ac4_iop_fill(addr, 0x20000); assert(vag_full[1][1] && !vag_full[4][2]);
    ps2_ac4_iop_fill(addr + 0x10000, 2048); assert(!vag_full[1][1]);
    /* The mask bit is off while a block is read: the channel plays on to the end
       of its buffer, waits there, and goes on with the new block when it is back. */
    reset();
    gains[28][0] = 32767;
    for (u32 b = 0; b < 4096; b++) number(vag_base + 0x60180 + 0x10000 + 16 * b, 1000 + (int)b);
    ps2_ac4_iop_fill(vag_base + 0x60180 + 0x10000, 0x10000);    /* EE channel 4 */
    vag_begin(4, 0x20000, 1, 4096); vag_mask(0x3F);
    vag_run(out, 28);
    vag_mask(0x3Fu & ~0x14u);
    assert(vag[2].enable == VAG_LAST);
    for (int b = 1; b < 4096; b++) {
        vag_run(memset(out, 0, sizeof out), 28);
        assert(out[2 * 27] == 999 + b);
    }
    vag_run(memset(out, 0, sizeof out), 28);
    assert(!out[2 * 27] && vag[2].enable == VAG_STOPPED && vag[2].cur == 2 && vag_underruns == 1);
    number(vag_base + 0x60180 + 0x20000, 77);
    ps2_ac4_iop_fill(vag_base + 0x60180 + 0x20000, 0x10000);
    vag_mask(0x3F);
    vag_run(memset(out, 0, sizeof out), 28);
    assert(out[2 * 27] == 76 && vag[2].status == VAG_ST_PLAY && vag_underruns == 1);
    /* end_PlayVag */
    { u32 stop[5] = { 3, 4 }; rpc(0x3F, 1, stop); }
    assert(vag[2].status == VAG_ST_IDLE && ee[RECV/4 + 5 + 2] == VAG_ST_IDLE);

    /* Whole tunes: 60 and 30 frames of the game a second, music and speech, a disc
       that needs a frame or two and one that needs half a second. */
    tunes[0] = (tune){ 13500, 2, 1 }; tunes[1] = (tune){ 9000, 14000, -1 };
    { const int both[] = { 0, 1 };
      assert(play(0, 800, 1, 14.5, both, 2) == 0 && !vag_underruns);
      assert(play(1, 1600, 1, 14.5, both, 2) == 0 && !vag_underruns);
      assert(play(4, 800, 1, 14.5, both, 2) == 0 && !vag_underruns);
      assert(play(0, 800, 30, 14.5, both, 2) == 0 && !vag_underruns); }
    /* A disc slower than the music: it waits, and then the right block follows. */
    tunes[0].then = -1;
    { const int one[] = { 0 };
      assert(play(0, 800, 180, 24.0, one, 1) > 0 && vag_underruns); }
    /* Speech that fits one block. */
    tunes[0] = (tune){ 300, 2, -1 };
    { const int one[] = { 0 }; assert(play(4, 800, 1, 1.0, one, 1) == 0); }
    /* Speech that is a little longer than one buffer: 1536 bytes, as in the ninth mission, one sector less a block, and one sector. */
    for (int rest = 96; rest <= 128; rest += rest == 96 ? 31 : 1) {
        const int one[] = { 0 };
        tunes[0] = (tune){ 4096 + rest, 2, -1 };
        assert(heard(0, 4) == (rest < 128 ? 4096 : 4224));
        assert(play(4, 800, 1, 4.0, one, 1) == 0);
        assert(play(4, 1600, 1, 4.0, one, 1) == 0);
    }
    puts("PASS: final block, stereo/volume/mute, staging reads, play mask, stop; "
         "tunes without a hole at every change of buffer, joined without a gap, and over a slow disc");
}
'''
compiler, env = compiler_environment()
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp/'test.c').write_text(prelude + source[start:end].split('/* Entry hook')[0] + test, encoding='utf-8')
    subprocess.run([compiler,'-std=gnu2x','-O2',str(tmp/'test.c'),
                    '-o',str(tmp/'test.exe'),'-lpthread'], check=True, env=env)
    subprocess.run([str(tmp/'test.exe')], check=True, env=env)
