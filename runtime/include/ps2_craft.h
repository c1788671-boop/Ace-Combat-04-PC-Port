#ifndef PS2_CRAFT_H
#define PS2_CRAFT_H

/* Light on aircraft and other solid objects.  AC4 sends their triangles already lit, one
   colour a corner; which way each surface faces is worked out again here from the
   triangles, for gs.frag to light every pixel.  Positions are in the camera's axes
   (right, down, ahead) in game units. */

#include "ps2_cloud.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_CRAFT_TRIS 8192     /* in one frame; the rest keep the game's light */

/* The last part of the uniform block of sea.glsl, std140. */
typedef struct {
    float lens[4];              /* 1 / focal lengths, middle of the picture, in game pixels */
    float sun[4];               /* direction to the sun; w: how much a unit is in the shadow map */
    float up[4];                /* up; w: 1 when there is a shadow map */
    float sunlight[4];          /* colours, 1 = the paint as it is */
    float above[4], below[4];   /* light from the sky and from the ground */
    float sky[4], skyline[4], ground[4];    /* what is mirrored */
    float map[3][4];            /* position to place in the shadow map */
} ps2_craft_uniform;

typedef struct { float x, y, z; } ps2_craft_vec;

/* corner: three a triangle, as the game stores them (pixels, stored depth).  Fills view
   (positions) and normal, the smooth direction at each corner on the side that is seen. */
void ps2_craft_normals(const ps2_cloud_camera *cam, const ps2_craft_vec *corner, u32 tris,
                       ps2_craft_vec *view, ps2_craft_vec *normal);

/* The game's own direction for a corner, from where it looks up its picture of the sun:
   s = 0.5 + 0.5 * east, t = 0.5 - 0.5 * north.  normal: the one worked out above, which says
   whether it is the upper or the lower side; replaced unless the two disagree. */
void ps2_craft_shine(const ps2_cloud_camera *cam, float s, float t, ps2_craft_vec *normal);

/* Fits a shadow map around the object nearest the camera.  casts: 1 for each triangle that
   throws a shadow; it becomes 0 for those that are too far off.  Fills u->map, u->sun[3] and
   u->up[3], and place (0..1 on each axis, the last towards the sun) for the corners that remain; returns how many
   triangles that is. */
u32 ps2_craft_shadow(const ps2_craft_vec *view, u32 tris, u8 *casts, ps2_craft_vec *place,
                     ps2_craft_uniform *u);

/* Sky colours from the vertices of the game's sky; keeps the last ones while none is in
   view.  haze: the colour of the game's fog, used until a sky was seen. */
void ps2_craft_sky(const ps2_cloud_camera *cam, const ps2_sky_point *p, u32 n,
                   const float *haze, ps2_craft_uniform *u);

#ifdef __cplusplus
}
#endif
#endif
