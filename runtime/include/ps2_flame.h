#ifndef PS2_FLAME_H
#define PS2_FLAME_H

/* Afterburners.  AC4 shows one as a glowing disc in the nozzle and seven soft sprites in a row behind
   it, each a flat picture that faces the camera.  From where those are in space this finds the place,
   direction, size and strength of each flame; flame.frag draws it as one thing.  All places are seen
   from the camera, right, down and ahead, in game units. */

#include "ps2_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_FLAME_MOST 32       /* engines in one picture */
#define PS2_FLAME_PUFFS 7       /* sprites behind each nozzle */

typedef struct { float at[3], half, alpha; } ps2_flame_sprite;     /* middle, half a side, 0..1 */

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

/* Finds the flames.  slack: how far a place may be off, for each unit of its distance.  `used` tells
   which of the puffs belong to a flame, `from` which disc each flame has.  Returns how many. */
u32 ps2_flame_find(const ps2_flame_sprite *disc, u32 discs, const ps2_flame_sprite *puff, u32 puffs,
                   double slack, ps2_flame *out, u8 *used, u32 *from);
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
