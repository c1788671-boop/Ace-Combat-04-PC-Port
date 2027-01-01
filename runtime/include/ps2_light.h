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
    float cover;                /* how much of the sky the clouds cover by the mission's briefing, 0..1; 0 where it says nothing */
} ps2_light_scene;

/* 0..1, from half covered to closed: how far the clouds are the sky.  The game has painted such a mission in dim light
   already.  So what these clouds hold back of the sun's light comes from all over the sky instead of being lost. */
float ps2_light_closed(const ps2_light_scene *s);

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
                                   first: how much brighter lit ground gets than the game paints it; w of the second: from
                                   ps2_light_closed */
    float to[4];                /* direction to the sun in the picture's axes; w: 1 when the clouds' shadows are torn as the clouds
                                   are, 0 when they are soft: the game shows no clouds that would throw them */
    float glow[4];              /* the colour of the haze around it; w: 0 where there is none */
    float tone[4];              /* the finished picture: how much contrast and colour it gets, how much of the purple in its blue goes */
    float white[4];             /* and by how much red, green and blue grow, against the green of some skies */
    float place[4];             /* where the camera is, east, north and up, within PS2_LIGHT_NEAR metres: as exact as what is drawn on the ground
                                   close by has to be, which goes on into itself there; w: 1 when there is something to draw on it */
    float built[PS2_LAND_BUILT * PS2_LAND_BUILT];       /* from ps2_land_built */
    float woods[4];             /* the picture of what grows around the camera: what part of it a metre is, and for how many metres each way from the
                                   camera it is sure to be there; 0: there is none.  And what ps2_land_roofs says */
    u32 bare[PS2_LAND_BARE];    /* from ps2_land_bare */
} ps2_light_uniform;
#define PS2_LIGHT_NEAR 640.0

/* The clouds' own colours, from ps2_cloud_game_light: in many missions their dark side is all but black, for the game only
   paints folds with it.  Clouds with volume need what the sky gives them there. */
void ps2_light_clouds(const ps2_light_scene *s, float lit[3], float dark[3]);
/* How much light, as a part of the way from the dark colour to the lit one, comes through clouds that close the sky: so much that
   from below they are as bright on the whole as the sky that the game has painted. */
float ps2_light_through(const ps2_light_scene *s, const float lit[3], const float dark[3]);
/* Those of the clouds of ice (ps2_cloud_ice_read), for which the game has none: white in the sun's colour, and the sky's. */
void ps2_light_ice(const ps2_light_scene *s, float lit[3], float dark[3]);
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
