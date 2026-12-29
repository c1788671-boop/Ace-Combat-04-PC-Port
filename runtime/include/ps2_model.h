#ifndef PS2_MODEL_H
#define PS2_MODEL_H

/* The models that AC4 gives to VU1, as they are in its memory: corners in the model's own
   axes with their normals, and the matrix that puts them into the picture.  What reaches the GS
   has lost all of that: it is cut at the edges of the picture and rounded to a sixteenth of a pixel.
   Each is noted while its picture is recorded, together with the draw that shows it. */

#include "ps2_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_MODEL_MOST 512              /* in one picture */
#define PS2_MODEL_STRIPS 16384
#define PS2_MODEL_CORNERS 49152
#define PS2_MODEL_FAR 25000.0f          /* game units; what is further away is not noted */

typedef struct { float at[3], normal[3], s, t; u8 rgba[4]; } ps2_model_corner;
typedef struct {
    u32 first, count;                   /* its corners; each after the second makes a triangle with the two before */
    u32 model;
    u32 draw;                           /* 1 + the first of the picture's draws that shows it; 0: none does */
} ps2_model_strip;
typedef struct {
    float place[4][4];                  /* row vector times this: x, y, z, w on the screen */
    float turn[3][3];                   /* where the model's x, y and z point: east, down, north */
    u32 first, count;                   /* its strips, which follow each other */
} ps2_model;
typedef struct { u32 first, count, model; } ps2_model_range;        /* corners of the picture's draws */

typedef struct {
    ps2_model model[PS2_MODEL_MOST];
    ps2_model_strip strip[PS2_MODEL_STRIPS];
    ps2_model_corner corner[PS2_MODEL_CORNERS];
    ps2_model_range range[PS2_MODEL_STRIPS * 2u];
    u32 models, strips, corners, ranges;
    u32 from;                           /* split screen has two views: the first model that belongs to the one that is drawn, */
    float aside;                        /* and how far to the right of the picture's middle that one has its own */
} ps2_model_list;

extern ps2_model_list *ps2_model_rec;   /* for the picture that is recorded; NULL: nobody wants them */
extern u32 ps2_model_now;               /* 1 + the strip that VU1 works on */

/* VU1 is about to run on the data at `top` (quadwords): notes it if it is part of a model. */
void ps2_model_strip_begin(const u8 *mem, u32 size, u32 top);
/* The renderer records these corners of draw number `draw`. */
void ps2_model_drawn(u32 draw, u32 first, u32 count);

#ifdef __cplusplus
}
#endif
#endif
