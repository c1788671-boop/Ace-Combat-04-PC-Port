#ifndef PS2_SEA_H
#define PS2_SEA_H

/* The camera over the sea, solved from the triangles AC4 draws the ground with,
   and the values gs.frag needs to draw modern water there (shaders/sea.glsl). */

#include "ps2_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_SEA_WAVES 8

/* A vertex of the cloud shadow layer: screen position, and position on the map
   (s/q, t/q; 1 = 131072 game units) with q = 1 / distance. */
typedef struct { float x, y, s, t, q; } ps2_sea_point;
typedef struct { float x, y, r, g, b; } ps2_sky_point;      /* colours 0..1 */

/* The uniform block of sea.glsl, std140. */
typedef struct {
    float px[4], py[4], pq[4], eye[4];
    float horizon[4], high[4], deep[4];
    float fog[4], view[4];
    float wave[PS2_SEA_WAVES][4], drift[PS2_SEA_WAVES][4];
    float depth[4];             /* stored depth = x / distance - y; z: where the sky begins */
} ps2_sea_uniform;

typedef struct {
    int ok;
    double focal;               /* pixels, vertical */
    double units;               /* game units per map unit */
    double height;              /* metres above the sea */
    double up[3];               /* in camera axes: right, down, forward */
    double east[3], north[3];   /* the map's two directions, likewise */
    double at[3];               /* metres east, north and up */
    double pixel_shape;         /* width of a pixel over its height */
    double cx, cy;
} ps2_sea_camera;

/* Solves the camera and fills px, py, pq and eye.  w, h: the picture in game
   pixels; aspect: its shape on screen.  Returns 0 and leaves eye[3] = 0 if the
   points do not show enough of one flat surface. */
int ps2_sea_solve(const ps2_sea_point *p, u32 n, float w, float h, float aspect,
                  ps2_sea_camera *cam, ps2_sea_uniform *u);

/* Takes the sky colours from the vertices of the game's sky.  Call it every
   frame, also with none: after half a second without a sky it forgets the old
   one.  Returns 0 if the colours are not known; the sea cannot be drawn then. */
int ps2_sea_sky(const ps2_sea_camera *cam, const ps2_sky_point *p, u32 n,
                 ps2_sea_uniform *u);

void ps2_sea_waves(double seconds, ps2_sea_uniform *u);

#ifdef __cplusplus
}
#endif
#endif
