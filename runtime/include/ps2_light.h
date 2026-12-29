#ifndef PS2_LIGHT_H
#define PS2_LIGHT_H

/* The light on the whole scene, for sea.glsl: sunshine and shade on the ground and the sea, the shadows of the clouds,
   the bright haze around the sun, and how bright the finished picture is.  AC4 paints the ground, the sky and the clouds in
   colours of their own for each mission and lights only what stands on the ground; the colours of that light, and
   the direction to the sun, are what all of this is made from.
   Lengths are metres; the world's axes are east, north and up. */

#include "ps2_cloud.h"
#include "ps2_land.h"
#include "ps2_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_LIGHT_LEVELS 10     /* the map of the light on the land has the places of ps2_land_shape and so many sizes of it */
#define PS2_LIGHT_BYTES (2u * (4u * PS2_LAND_PLACES * PS2_LAND_PLACES - 1u) / 3u)

/* Hills and mountains in the light: two bytes for each place: half of how much sun it gets, where flat ground gets 1, and
   how much of the sky it sees.  `high` and `bright` are from ps2_land_shape.  Many of the game's pictures have such light in
   them already, from the same side: the more of it there is, the less is added. */
void ps2_light_land(const float *high, const float *bright, const float sun[3], u8 *map);
/* How bright the land is on the whole, 0..1, or 0 where there is hardly any. */
float ps2_light_bright(const float *bright);

/* What is known about the light of a mission.  Colours as on the screen. */
typedef struct {
    float way[3];               /* direction to the sun or the moon */
    float sun[3], second[3], all[3];    /* the game's light on solid things: the sun's, from the other side, from everywhere */
    float horizon[3], high[3];  /* the sky there, and 45 degrees up */
    int sky;                    /* these two are known */
    float land;                 /* from ps2_light_bright */
} ps2_light_scene;

/* The end of the uniform block of sea.glsl, std140. */
typedef struct {
    float lens[4];              /* 1 / focal lengths, middle of the picture, in the game's pixels */
    float east[4], north[4], up[4];     /* the world's axes in the picture's: right, down, ahead; w: where the camera is on
                                   the map of the light on the land, 0..1 from west to east and from south to north */
    float cast[4];              /* where it is on the map of the clouds; z: how much of either map is a metre; w: how much of
                                   the sun a thick cloud holds back, 0 without clouds */
    float slant[4];             /* so many metres east and north for each metre up towards the sun; the middle of the clouds
                                   above the camera, and how far they reach around that */
    float sunny[4], shady[4];   /* light, whose square root is what the screen shows: from the sun, and from the sky; w of the
                                   first: how much brighter lit ground gets than the game paints it */
    float to[4];                /* direction to the sun in the picture's axes; w: 1 when the clouds' shadows are torn as the clouds
                                   are, 0 when they are soft: the game shows no clouds that would throw them */
    float glow[4];              /* the colour of the haze around it; w: 0 where there is none */
    float tone[4];              /* the finished picture: how much contrast and colour it gets, how much of the purple in its blue goes */
    float white[4];             /* and by how much red, green and blue grow, against the green of some skies */
} ps2_light_uniform;

/* The clouds' own colours, from ps2_cloud_game_light: in many missions their dark side is all but black, for the game only
   paints folds with it.  Clouds with volume need what the sky gives them there. */
void ps2_light_clouds(const ps2_light_scene *s, float lit[3], float dark[3]);
/* The haze around the sun. */
void ps2_light_glow(const ps2_light_scene *s, float glow[4]);
/* The light on aircraft, from the sun, from above and from below: by day their shaded side is half as bright as the other. */
void ps2_light_craft(const ps2_light_scene *s, float sun[3], float above[3], float below[3]);
/* The colour one sees looking down into the water: the game's is paler than that of deep water by day. */
void ps2_light_water(const ps2_light_scene *s, float deep[3]);

/* Fills it.  layer: the clouds that cast shadows, or NULL. */
void ps2_light_view(const ps2_light_scene *s, const ps2_cloud_camera *cam, const ps2_cloud_layer *layer, ps2_light_uniform *u);

#ifdef __cplusplus
}
#endif
#endif
