#ifndef PS2_SEA_H
#define PS2_SEA_H

/* The camera over the sea, solved from the triangles AC4 draws the ground with,
   and the values gs.frag needs to draw modern water there (shaders/sea.glsl). */

#include "ps2_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_SEA_WAVES 8
#define PS2_SEA_HAZE 48         /* colours of the sky around the horizon, 0.01 apart in the sine of the angle, */
#define PS2_SEA_HAZE_LOW 16     /* so many of them below it */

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
    float ray[4];               /* 1 / focal lengths, middle of the picture */
    float rise[4];              /* upwards in the picture's axes */
    float reach[4];             /* the haze's length in metres; where the game's ground gives way to ps2_land's; w: 1 when one haze lies over all */
    float shine[4];             /* direction to the sun: east, north, up; whether this is country with woods */
    float glow[4];              /* the colour of its reflection; w: how much of it */
    float haze[PS2_SEA_HAZE][4];        /* what things turn to in the haze, by the angle they are seen at */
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

/* Takes the sky colours from the vertices of the game's sky.  Without any, as when
   the nose points down, the last ones stay.  Call it every frame, also without a
   camera: after half a second it forgets them, for this is another scene.  Returns 0
   if the colours are not known; the sea cannot be drawn then. */
int ps2_sea_sky(const ps2_sea_camera *cam, const ps2_sky_point *p, u32 n,
                 ps2_sea_uniform *u);

/* The colours of the haze: exactly those the sky has at the same angle in this picture, so that
   nothing stands out from it at the horizon.  After ps2_sea_sky. */
void ps2_sea_haze(const ps2_sea_camera *cam, const ps2_sky_point *p, u32 n, ps2_sea_uniform *u);

void ps2_sea_waves(double seconds, ps2_sea_uniform *u);

/* The colour of the sun's reflection from the game's picture of it, 64 by 64 pixels of `rgba` from its first on, `wide`
   pixels in a row.  Returns 0 if that shows something else. */
int ps2_sea_glow(const u8 *rgba, u32 wide, float colour[3]);

#ifdef __cplusplus
}
#endif
#endif
