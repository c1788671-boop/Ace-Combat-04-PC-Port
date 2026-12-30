#ifndef PS2_FLAME_H
#define PS2_FLAME_H

/* Afterburners.  AC4 shows one as a glowing disc in the nozzle and seven soft sprites in a row behind
   it.  Its memory has a record of each: from that comes the place, direction and strength of the flame, which
   flame.frag draws as one thing.  The game leaves out every sprite whose middle is not in the picture, so they
   only tell what to take out of that.  Unless it says otherwise, places are seen from the camera, right,
   down and ahead, in game units. */

#include "ps2_cloud.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_FLAME_MOST 8        /* the game has records of so many engines, all of them its players' */

typedef struct {
    u32 puffs;                  /* sprites behind the disc; 0: there is no such engine, or it has no afterburner */
    u32 type;                   /* of the aircraft, 0..255 */
    double at[3];               /* the middle of the disc, metres east, north and up */
    double back[3], side[3];    /* out of the nozzle, and to the right of the aircraft, east, north and up, 1 long */
    float half, step;           /* half a side of the disc; how far the sprites are apart; game units */
    float strength, glow;       /* as below */
} ps2_flame_engine;

typedef struct { ps2_flame_engine engine[PS2_FLAME_MOST]; } ps2_flame_world;

typedef struct {
    float at[3];                /* the disc */
    float along[3];             /* backwards out of the nozzle, 1 long */
    float radius;               /* of the nozzle; if that is flat, half its width */
    float lip;                  /* how far behind the disc it ends; if it is flat, in its middle */
    float strength, glow;       /* of what is behind the nozzle and of the disc, 0..1 */
    float high;                 /* 0: the nozzle is round; else a flat box, and this is half its height */
    float tip;                  /* how much less far back its flaps reach at the sides */
    float side[3];              /* across it, the way it is wide, 1 long */
} ps2_flame;

/* The records as the game's memory has them now. */
void ps2_flame_read(const u8 *ram, ps2_flame_world *w);
/* Between two readings: a for 0, b for 1. */
void ps2_flame_between(const ps2_flame_world *a, const ps2_flame_world *b, double t, ps2_flame_world *w);
/* The flame as that camera sees it, with a nozzle that is not measured yet.  Returns 0 if there is none. */
int ps2_flame_seen(const ps2_flame_engine *e, const ps2_cloud_camera *cam, ps2_flame *f);
/* Which of its sprites one in the picture is: 0 the disc, 1 and more those behind it, less than 0 none of them.
   at: its middle; disc: whether it looks like one; slack: how far a place may be off, for each unit of its distance. */
int ps2_flame_sprite(const ps2_flame_engine *e, const ps2_flame *f, const float at[3], int disc, double slack);
/* Where the nozzle ends: at the last ring of the aircraft's corners around the flame.  at: such corners.
   Sets lip and radius, or returns 0 if there is no ring. */
int ps2_flame_nozzle(ps2_flame *f, const float (*at)[3], u32 n, double slack);
/* Whether it is a flat box, as on the F-22: measured inside, between its flaps and its walls.  at: the corners
   of the aircraft's triangles, three for each.  Sets all that is said of nozzles above, or returns 0. */
int ps2_flame_flat(ps2_flame *f, const float (*at)[3], u32 n);
/* The part of the picture a flame can be seen in: left, top, right, bottom.  fx, fy, cx, cy: the
   lens; w, h: the picture.  Returns 0 if that is nothing. */
int ps2_flame_box(const ps2_flame *f, double fx, double fy, double cx, double cy, float w, float h, float box[4]);

#ifdef __cplusplus
}
#endif
#endif
