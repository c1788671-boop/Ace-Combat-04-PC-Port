#ifndef PS2_CLOUD_H
#define PS2_CLOUD_H

/* Clouds with volume in place of AC4's flat cloud cards: where each cloud is in the
   world, followed from frame to frame, and the values cloud.frag needs to draw it.
   Lengths are metres; the world's axes are east, north and up. */

#include "ps2_runtime.h"
#include "ps2_sea.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_CLOUD_MOST  32      /* drawn at once; cloud.frag has the same number */
#define PS2_CLOUD_KNOWN 96      /* remembered */
#define PS2_CLOUD_NOISE 64      /* the noise is a cube with this side */

typedef struct {
    int ok;
    double right[3], down[3], ahead[3];     /* the picture's axes in the world */
    double at[3];
    double fx, fy, cx, cy;                  /* game pixels */
    double depth[2];                        /* stored depth = [0] / distance in game units - [1] */
} ps2_cloud_camera;

/* A cloud card as the game draws it: middle and half size in game pixels, stored
   depth, alpha 0..128. */
typedef struct { float x, y, rx, ry, z, alpha; } ps2_cloud_card;

typedef struct {
    double at[3], radius[2];    /* middle; half size sideways and upwards */
    float seed;
    float solid;                /* 0..1, how much of the light it stops */
    float shown;                /* follows `solid` slowly, so nothing jumps */
    u32 missed;                 /* frames since the game last drew it */
    int used;
} ps2_cloud;

typedef struct { ps2_cloud cloud[PS2_CLOUD_KNOWN]; double at[3]; int any; } ps2_cloud_sky;

/* The uniform block of cloud.frag, std140. */
typedef struct {
    float right[4], down[4], ahead[4];      /* w: count, seconds, steps */
    float lens[4];                          /* fx, fy, cx, cy in game pixels */
    float sun[4];                           /* direction to the sun; w: 1 when known */
    float shade[4], lit[4];                 /* the mission's cloud colours */
    float depth[4];                         /* as in ps2_sea_uniform */
    float place[PS2_CLOUD_MOST][4];         /* middle, from the camera; w: seed */
    float size[PS2_CLOUD_MOST][4];          /* half sizes sideways and upwards; z: how solid */
} ps2_cloud_uniform;

/* The game's own camera: its world-to-picture matrix (16 floats, world y down) and the
   two focal lengths.  Returns 0 if that is not a camera. */
int ps2_cloud_game_camera(const float *m, float fx, float fy, float w, float h,
                          ps2_cloud_camera *cam);
/* The same from the camera solved over the sea. */
void ps2_cloud_sea_camera(const ps2_sea_camera *sea, ps2_cloud_camera *cam);
/* Largest difference between two cameras' axes. */
double ps2_cloud_camera_gap(const ps2_cloud_camera *a, const ps2_cloud_camera *b);

/* Takes this frame's cards and updates the clouds that are known. */
void ps2_cloud_follow(ps2_cloud_sky *sky, const ps2_cloud_camera *cam,
                      const ps2_cloud_card *cards, u32 n, float w, float h);
/* Fills the uniform block with the clouds in view, nearest first; returns how many. */
u32 ps2_cloud_view(const ps2_cloud_sky *sky, const ps2_cloud_camera *cam,
                   float w, float h, ps2_cloud_uniform *u);

/* Noise that repeats on every side: a cube of PS2_CLOUD_NOISE^3 RGBA values.  R: billows,
   G, B, A: finer and finer cells. */
void ps2_cloud_noise(u8 *rgba);

#ifdef __cplusplus
}
#endif
#endif
