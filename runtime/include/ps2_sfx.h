#ifndef PS2_SFX_H
#define PS2_SFX_H

/* Modern sound effects: real recordings (runtime/sounds, public domain) take the place of the
   game's own, one for one.  The game still decides what sounds when, how loud, from which
   side and how high; it only stores its effects at 8 to 22 kHz, the engines as loops of one
   or two seconds.  Added are wind, clouds and rain.  Off, or without the
   recordings, the sound chip's own mix is not touched. */

#include "ps2_runtime.h"

/* What can stand in for a waveform of the game.  Loops first, then what plays once. */
enum {
    SFX_OVER = -1,              /* was replaced, and has ended: silent until the next begins */
    SFX_NONE,
    SFX_IDLE, SFX_BODY, SFX_ROAR, SFX_BURNER, SFX_SEAT,         /* the player's own engine */
    SFX_NEAR, SFX_WHINE, SFX_FAR, SFX_DISTANT, SFX_PROP, SFX_PROP_NEAR,     /* other aircraft */
    SFX_GUN, SFX_WIND, SFX_CLOUD, SFX_RAIN, SFX_PATTER, SFX_SHOWER, SFX_SNOW,
    SFX_BLAST, SFX_BLAST_FAR, SFX_LAUNCH, SFX_PASS, SFX_GUN_START, SFX_GUN_END, SFX_BURNER_ON, SFX_BOOM, SFX_HIT,
    SFX_SPECIAL, SFX_DROP,              /* special weapons: a missile, a bomb let go */
    SFX_BOMB, SFX_BOMB_SEA, SFX_BOMB_FAR,       /* a bomb goes off: on land, in the water, on land far away */
    SFX_ROLES
};
#define SFX_LOOPS SFX_SNOW      /* the last loop */

/* One voice of the sound chip that a recording stands in for. */
typedef struct {
    int role;           /* SFX_NONE: the game's own waveform sounds */
    int fired;          /* what plays once has begun; for the cannon: which of its bursts, from 1 */
    int part;           /* of a heavy missile: 0 all, 1 let go, from 2: its motor lights, -1: both, one right after the other */
    double at;          /* where a loop is, in frames */
    float l, r;         /* loudness reached */
    float metres;       /* how far away it is, if it has a place in the world */
} ps2_sfx_voice;

/* Reads the recordings, on a thread of its own.  ps2_sfx_give is what it calls for each. */
void ps2_sfx_load(void);
int ps2_sfx_give(const char *name, const s16 *samples, u32 frames, int channels);
void ps2_sfx_ready(void);

/* All of the following is called with the sound chip locked.
   What the game knows of the voice that begins next: the number of the sound (its bank, and the
   tone in it), the middle of the pitches it picks from, whether it comes from the water, and how
   far away it is, in metres (0: it has no place). */
void ps2_sfx_about(u32 bank, u32 tone, u32 usual, int water, float metres);
/* A voice begins: wave names the waveform, loops tells whether it repeats. */
void ps2_sfx_key_on(ps2_sfx_voice *p, u32 voice, u32 wave, int loops);
/* How loud the own engine is, 1 as it was meant. */
void ps2_sfx_engine(float volume);
/* Before the voices of a stretch of n frames (at most 512); then one call for each voice that
   sounds, with the pitch and loudness the game gives it; then the end, which adds `rest`,
   the voices that stay as they are, and writes 16-bit stereo. */
void ps2_sfx_begin(u32 n);
void ps2_sfx_play(ps2_sfx_voice *p, u32 voice, u32 pitch, float l, float r);
void ps2_sfx_stop(ps2_sfx_voice *p, u32 voice);
void ps2_sfx_end(const float *rest, s16 *out);

/* Once a field, on the game's thread: `at` is the aircraft's position in metres. */
void ps2_sfx_fly(const double at[3], double seconds);
/* From the picture: how dense the cloud around the aircraft is, 0..1, how hard it rains outside of it, 0..1, whether
   the cloud holds snow, and whether it is seen from the pilot's seat, with or without the cockpit. */
void ps2_sfx_cloud(float inside, float rain, int snow, int pilot);
/* From the picture: a wreck of that size, 1 a fighter's, has hit the ground or the water so many metres away, on that side,
   -1 left to 1 right.  The game has no sound for that.  Heard at once. */
void ps2_sfx_crash(int water, float size, float metres, float side);
void ps2_sfx_reset(void);

#endif
