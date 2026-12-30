#ifndef PS2_WRECK_H
#define PS2_WRECK_H

/* Aircraft that are shot down.  AC4 takes one away in the same moment, or lets it fall in one piece.  Here
   its model, noted while it was drawn (ps2_model.h), is torn along ragged lines: wings, fins and the tail
   come off and fly on by themselves, burning and trailing smoke, sheets of skin and ribs fly around, and oil
   streams out of the tears.  Where the body comes down it explodes, and water or earth is thrown up.  All of it
   follows the game's own objects and its clock, so that a pause holds it and a replay repeats it.
   Lengths are metres.  The world's axes are east, north and up, an aircraft's own are right, down and nose. */

#include "ps2_cloud.h"
#include "ps2_land.h"
#include "ps2_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_WRECK_OBJECTS 160
typedef struct {
    double at[3], speed[3];     /* speed: metres a second */
    float turn[3][3];           /* where its right, down and nose point */
    int hp;                     /* 0: shot down */
    u8 type, kind;              /* kind: 0 flown by a player, 1 another aircraft */
    u8 gone;                    /* in a replay: how often in a row it was not there, 255: not seen yet */
    u8 still;                   /* how often in a row it had not moved though the clock went on */
} ps2_wreck_object;
#define PS2_WRECK_BURSTS 64
typedef struct {
    ps2_wreck_object object[PS2_WRECK_OBJECTS];
    struct { double at[3]; float size; u32 number; } burst[PS2_WRECK_BURSTS];   /* the game's explosions of aircraft; number: its own, 0 for none */
    u32 count;                  /* 0: no mission is flown */
    u32 scene;                  /* goes up with every mission, each new try, and each round of a replay */
    u32 clock;                  /* sixtieths of a second; stands still in a pause */
    u32 key, game;              /* what these two were made from */
    int lead;                   /* steps that clock has counted more than the game's own */
} ps2_wreck_world;

/* What the game's memory says about its aircraft (SLUS-20152).  w: what it said the last time, all 0 at first. */
void ps2_wreck_read(const u8 *ram, ps2_wreck_world *w);
/* Where all it has is just now, aircraft, vehicles and buildings that can be hit: metres east, north and up.  Returns how many. */
u32 ps2_wreck_placed(const u8 *ram, double (*at)[3], u32 most);
/* Between two of these: `then` for 0, `now` for 1. */
void ps2_wreck_between(const ps2_wreck_world *then, const ps2_wreck_world *now, double t, ps2_wreck_world *w);
/* Where an aircraft breaks apart, its own fire takes the place of the game's explosion (ps2_hle_wreck.c).  at: the
   middle of one, as the game has it.  1: a wreck is there, or begins with the next picture; -1: an aircraft is
   there that would break apart if this shot it down; 0: neither.  down: it is one of an aircraft that has hit the
   ground or the water, which none survives.  For the game's thread. */
int ps2_wreck_takes(const u8 *ram, const float at[3], int down);
/* Whether the aircraft whose record is there is shot down and has broken apart, or does with the next picture.  For the
   game's thread too. */
int ps2_wreck_torn(const u8 *ram, u32 record);
/* How many of a picture's models are just where the aircraft of this world are. */
u32 ps2_wreck_fits(const ps2_wreck_world *world, const ps2_model_list *l, const ps2_cloud_camera *cam);

#define PS2_WRECK_MOST 8        /* wrecks at one time; the oldest makes room */
#define PS2_WRECK_PIECES 8      /* large ones of one aircraft, its body first */
#define PS2_WRECK_CUTS 7
#define PS2_WRECK_HOLES 12
#define PS2_WRECK_PAINTS 64

/* The last part of the uniform block of sea.glsl, std140: what wreck.glsl needs to tear the skin. */
typedef struct {
    float lens[4];              /* 1 / focal lengths, middle of the picture */
    float piece[PS2_WRECK_MOST * PS2_WRECK_PIECES][3][4];   /* from the picture's axes in game units to the aircraft's */
    float state[PS2_WRECK_MOST * PS2_WRECK_PIECES][4];      /* seconds since the hit, how sooty, a number of its own, glow of the fireball */
    float cut[PS2_WRECK_MOST * PS2_WRECK_CUTS][3][4];       /* the plane; along it, and how large the teeth are; middle of
                                                               the section, a number of its own, heat (below 0: still whole), 0 */
    float hole[PS2_WRECK_MOST * PS2_WRECK_HOLES][4];        /* middle and radius */
} ps2_wreck_uniform;

/* Three make a triangle.  code: piece in bits 0-5, first and second cut + 1 in 6-11 and 13-18 with bits 12
   and 19 set beyond it, kind in 20-22, a number of its own in 23-28. */
enum { PS2_WRECK_SKIN, PS2_WRECK_INSIDE, PS2_WRECK_METAL, PS2_WRECK_RIB, PS2_WRECK_SHARD };
typedef struct { float at[3], normal[3], s, t; u32 code; } ps2_wreck_corner;    /* at: right, down, ahead of the camera in game units */
typedef struct { u32 first, count, paint; } ps2_wreck_group;                    /* corners with the same look */

/* Smoke, drops of oil, sparks, spikes of oil and splinters, flames, links of strands of oil, and the light of an
   explosion in the air: between two places, seen from the camera: right, down, ahead in metres.
   Bits 25 and 26 of the number of smoke, a drop or a spike say what it is made of: 0 what its name says, 1 water, 2 earth. */
enum { PS2_WRECK_SMOKE, PS2_WRECK_OIL, PS2_WRECK_SPARK, PS2_WRECK_SPIKE, PS2_WRECK_FLAME, PS2_WRECK_STRAND, PS2_WRECK_LIGHT };
typedef struct {
    float a[3], b[3];           /* smoke: its middle, and half of its length along the way it was drawn out */
    float ra, rb;               /* radius at a and at b */
    float heat, solid;          /* 0..1; heat of a spike: how far it has fallen apart; of a flame: 2 for one that an explosion shoots out;
                                   of smoke that is earth: its colour, red + 256 * green + 65536 * blue, each 0..255 */
    float age;                  /* seconds; of a spike of earth: its colour; of a spark: how far out of focus it is, 0..1 */
    u32 seed, kind;
} ps2_wreck_puff;               /* a link: heat and solid, age and the bits of seed are the line across the picture on which it ends
                                   at a and at b, for a radius of 1, where the next one begins; 0, 0: it has a round end */

void ps2_wreck_reset(void);
/* What tells the surface at a place, metres east and north, with its colour as it is seen; it returns 0 where that is not
   known.  There, and without it, is the sea. */
void ps2_wreck_ground(int (*at)(double east, double north, ps2_land_spot *s));
/* A new picture: the game's objects as they were when it was drawn, its models and its camera.  paint: gives
   a number below PS2_WRECK_PAINTS to the look of a draw (as in ps2_model_strip), or -1; fresh: whether that number still
   means the same.  hide: set to 1 for each model that must not be seen any more. */
void ps2_wreck_picture(const ps2_wreck_world *world, const ps2_model_list *l, const ps2_cloud_camera *cam,
                       int (*paint)(u32 draw), int (*fresh)(int paint), u8 *hide);
/* Split screen draws the same moment for two cameras, one after the other, and both see the same wrecks: which one is
   meant from now on, 0 or 1.  Each has its own oil on the glass. */
void ps2_wreck_view(u32 which);
/* Whether a wreck is painted with it; and that it means something else from now on. */
int ps2_wreck_uses(u32 paint);
void ps2_wreck_forget(u32 paint);
/* How many there are now, and whether a place (in the picture's axes, game units) is at one. */
u32 ps2_wreck_count(void);
int ps2_wreck_any(void);        /* 1: there is something to draw, one of them or what is left where it came down */
int ps2_wreck_near(const ps2_cloud_camera *cam, const float at[3], double round);
/* All that is solid.  Returns how many corners; groups holds how many looks. */
u32 ps2_wreck_solid(const ps2_cloud_camera *cam, ps2_wreck_corner *out, u32 most, ps2_wreck_group *group, u32 *groups,
                    ps2_wreck_uniform *u);
/* The rest, from far to near.  fine: pixels for each radian. */
u32 ps2_wreck_puffs(const ps2_cloud_camera *cam, double fine, ps2_wreck_puff *out, u32 most);
/* Oil that has reached the camera: how much, 0..1, for how many seconds it has been there, and a number of its own. */
void ps2_wreck_oil(float oil[3]);
/* Foam where something has fallen into the sea: metres east and north of the camera, how far it reaches, and how much of it is
   left, 0..1, on top of a number of its own.  The last part of the uniform block of sea.glsl; those that are there come first. */
#define PS2_WRECK_MARKS 16
typedef struct { float mark[PS2_WRECK_MARKS][4]; } ps2_wreck_foam;
void ps2_wreck_marks(const ps2_cloud_camera *cam, ps2_wreck_foam *f);
/* What is heard now of those that have come down, one after the other, 0 when there is no more: each once, when its sound has
   come as far as the camera, or the nearer of two.  side: -1 left to 1 right; size: against a fighter's. */
int ps2_wreck_heard(const ps2_cloud_camera *cam, float *metres, float *side, float *size, int *water);

#ifdef __cplusplus
}
#endif
#endif
