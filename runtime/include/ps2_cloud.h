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
    float sun[4];                           /* direction to the sun; w here, in shade and in depth: the way the camera flies */
    float shade[4], lit[4];                 /* the mission's cloud colours; lit w: 1 for wisps close by */
    float depth[4];                         /* as in ps2_sea_uniform */
    float place[PS2_CLOUD_MOST][4];         /* middle, from the camera; w: seed */
    float size[PS2_CLOUD_MOST][4];          /* half sizes sideways and upwards; z: how solid */
} ps2_cloud_uniform;

/* The game's own camera: its world-to-picture matrix (16 floats, world y down) and the
   two focal lengths.  Returns 0 if that is not a camera. */
int ps2_cloud_game_camera(const float *m, float fx, float fy, float w, float h,
                          ps2_cloud_camera *cam);
/* The colours that the mission's clouds have in the sun and in shadow, 0..1, from the game's memory.  It fills each cloud's
   picture with a mixture, lighter the more the sun is behind you, and paints light and shadow over it, each as strongly as
   the way you look asks for.  What would not be seen it leaves out: the picture does not tell which of the two it is.
   Returns 0, and leaves them alone, if there are none. */
int ps2_cloud_game_light(const u8 *ram, float lit[3], float dark[3]);
/* How hard it rains at a place, 0..1, by the game's own rule for the map that is flown: everywhere over Crowne Beach, and
   in the first mission wherever its clouds are thick.  It ends a little below the height of the clouds. */
double ps2_cloud_game_rain(const u8 *ram, const double at[3]);
/* The same from the camera solved over the sea. */
void ps2_cloud_sea_camera(const ps2_sea_camera *sea, ps2_cloud_camera *cam);
/* The other way round: what is needed to draw the sea, from the game's own camera. */
void ps2_cloud_to_sea(const ps2_cloud_camera *cam, ps2_sea_camera *sea, ps2_sea_uniform *u);
/* Between two cameras: a for 0, b for 1. */
void ps2_cloud_camera_between(const ps2_cloud_camera *a, const ps2_cloud_camera *b, double t, ps2_cloud_camera *cam);
/* Largest difference between two cameras' axes. */
double ps2_cloud_camera_gap(const ps2_cloud_camera *a, const ps2_cloud_camera *b);

/* Takes this frame's cards and updates the clouds that are known. */
void ps2_cloud_follow(ps2_cloud_sky *sky, const ps2_cloud_camera *cam,
                      const ps2_cloud_card *cards, u32 n, float w, float h);
/* Fills the uniform block with the clouds in view, nearest first; returns how many. */
u32 ps2_cloud_view(const ps2_cloud_sky *sky, const ps2_cloud_camera *cam,
                   float w, float h, ps2_cloud_uniform *u);

/* What the clouds do to an aircraft that flies among them. */
typedef struct {
    float inside;               /* 0..1, how dense the cloud is around it */
    float light;                /* 0..1, how much of the sun reaches it */
    float wet;                  /* 0..1, how much water is on the glass */
    float rain;                 /* 0..1, whether more is landing on it now */
    double run;                 /* for how many seconds the wind has pushed the water, up to 512 */
    double speed;               /* metres a second */
    float lens, dry;            /* 0..1, drops on a camera without a canopy; seconds since the last cloud or rain */
    float mist;                 /* 0..1, how many of those have come out of a cloud: they are small */
    double at[3], seconds;
    double way[3];              /* where it is going; length 1, or 0 when it hardly moves */
    int any;
    int snow;                   /* set by the caller: these clouds hold snow, which leaves everything dry */
    float falls;                /* set by the caller: how hard it rains here outside of the clouds, 0..1 */
    int held;                   /* set by the caller: the scene stands still, as in a pause, and the rain with it */
    float shower;               /* `falls`, followed within a second */
    double toward[3];           /* where the rain comes from, seen from the aircraft; length 1 */
    double through;             /* metres that it has come nearer, up to 4096 */
} ps2_cloud_flight;

/* Light on the canopy glass, the end of the block in sea.glsl.  Directions are in the
   picture's axes: right, down, ahead. */
typedef struct {
    float wind[4];              /* where the wind meets the glass; w: how wet it is */
    float side[4];              /* across that, to the aircraft's right; w: how long the water has run */
    float over[4];              /* across both, upwards; w: 0..1, whether it is raining on it */
    float lens[4];              /* focal lengths and middle, in game pixels */
    float light[4];             /* direction to the sun; w: how much of it arrives */
    float area[4];              /* the picture's size in game pixels; z: stored depth of the cockpit and nearer;
                                   w: how wet the lens of a camera outside is */
    float up[4];                /* upwards in the world */
    float oil[4];               /* of an aircraft that was shot down (ps2_wreck.h): how much of it, for how many seconds,
                                   a number of its own; w: 1 on the canopy, 0 on the lens of a camera outside */
    float rain[4];              /* where the rain in the air comes from; w: how hard it rains */
    float fall[4];              /* across that; w: how far it has come, in metres */
    float air[4];               /* x: how dense the cloud around it is; y: how much of the water on the lens is from one */
} ps2_glass_uniform;

/* `noise`: the values of ps2_cloud_noise.  Moves the flight on to this frame. */
void ps2_cloud_fly(ps2_cloud_flight *f, const ps2_cloud_sky *sky, const u8 *noise,
                   const double at[3], const float sun[3], double seconds);
/* `craft`: the aircraft's right, down and nose, east, north, up. */
void ps2_cloud_glass(const ps2_cloud_flight *f, const ps2_cloud_camera *cam,
                     const double craft[3][3], const float sun[3], ps2_glass_uniform *u);

/* Noise that repeats on every side: a cube of PS2_CLOUD_NOISE^3 RGBA values.  R: billows,
   G, B, A: finer and finer cells. */
void ps2_cloud_noise(u8 *rgba);

#ifdef __cplusplus
}
#endif
#endif
