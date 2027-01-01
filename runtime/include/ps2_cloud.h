#ifndef PS2_CLOUD_H
#define PS2_CLOUD_H

/* Clouds with volume in place of AC4's flat cloud cards: where there are clouds, by the
   game's own map of them, and the values cloud.frag needs to draw them.
   Lengths are metres; the world's axes are east, north and up. */

#include "ps2_runtime.h"
#include "ps2_sea.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_CLOUD_NOISE 64      /* the noise is a cube with this side */
#define PS2_CLOUD_MAP   512     /* the map of the clouds is a square with this side */
#define PS2_CLOUD_LEVELS 10     /* so many sizes of it, each half as wide as the one before */

typedef struct {
    int ok;
    double right[3], down[3], ahead[3];     /* the picture's axes in the world */
    double at[3];
    double fx, fy, cx, cy;                  /* game pixels */
    double depth[2];                        /* stored depth = [0] / distance in game units - [1] */
} ps2_cloud_camera;

/* The clouds over the map that is flown: one layer, thicker and thinner from place to place, which the wind carries on. */
typedef struct {
    int any;
    double middle, high, low;   /* how high its middle is, and how far it reaches above and below that where it is thickest; towers
                                   rise higher */
    double wide;                /* the billows repeat after so many metres */
    double moved[2];            /* how far the wind has carried it, east and north */
    double age;                 /* seconds of the scene, which stand still in a pause and come again in the replay */
    u32 map;                    /* where the game's memory has how thick it is: 256 by 256 bytes */
    int shades;                 /* the game lays its shadow on the ground, in some missions without drawing such clouds */
    int few;                    /* it has fewer cards than in any mission: that is the opening, where aircraft fly before a clear sky */
    double cover;               /* how much of the sky it should cover, 0..1, by the mission's briefing; 0: as much as in the game */
    int ice;                    /* it is a layer of ps2_cloud_ice_read */
    int flat;                   /* no towers rise out of it */
    int showers;                /* and snow falls in showers, from above it to the ground */
} ps2_cloud_layer;

/* What the briefing of a mission says about its sky. */
typedef struct {
    double cover;               /* how much of it there are clouds in, 0..1 */
    double height;              /* metres */
    int ice;                    /* they are cirrus, thin clouds of ice */
} ps2_cloud_briefing;

/* The uniform block of cloud.frag, std140. */
typedef struct {
    float right[4], down[4], ahead[4];      /* the picture's axes; w: 0, or from ps2_cloud_ice_limit; how many metres around the camera are
                                               free of clouds; steps */
    float lens[4];                          /* fx, fy, cx, cy in game pixels */
    float sun[4];                           /* direction to the sun; w: 1 for a layer without a hole */
    float shade[4], lit[4];                 /* the mission's cloud colours; w: from ps2_light_through; how much higher than the rest of the layer
                                               its towers reach, 1: none */
    float depth[4];                         /* as in ps2_sea_uniform */
    float layer[4];                         /* the middle's height above the camera, how far it reaches up and down, 1 / wide */
    float map[4];                           /* where the camera is on the map, 0..1; how much of it is a metre; how far clouds are drawn */
    float from[4];                          /* where the camera is among the billows, 0..10 */
    float fog[4], high[4];                  /* the haze: below the horizon, and 45 degrees up; fog w: metres after which a third is left in it */
    float haze[PS2_SEA_HAZE][4];            /* and around the horizon, as in ps2_sea_uniform */
    float glow[4];                          /* as in ps2_light_uniform */
    float snow[4];                          /* showers: where the camera is on the map of the swells, 0..1; how high above the sea; how much light a
                                               metre of the hardest takes, 0: none */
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
   in the first mission wherever its clouds are thick.  With a `map` from ps2_cloud_map it does so only as far as that has
   clouds there, too.  It ends a little below the height of the clouds. */
double ps2_cloud_game_rain(const u8 *ram, const u8 *map, const double at[3]);
/* The same from the camera solved over the sea. */
void ps2_cloud_sea_camera(const ps2_sea_camera *sea, ps2_cloud_camera *cam);
/* The other way round: what is needed to draw the sea, from the game's own camera. */
void ps2_cloud_to_sea(const ps2_cloud_camera *cam, ps2_sea_camera *sea, ps2_sea_uniform *u);
/* Between two cameras: a for 0, b for 1. */
void ps2_cloud_camera_between(const ps2_cloud_camera *a, const ps2_cloud_camera *b, double t, ps2_cloud_camera *cam);
/* Largest difference between two cameras' axes. */
double ps2_cloud_camera_gap(const ps2_cloud_camera *a, const ps2_cloud_camera *b);

/* The clouds as the game's memory has them now.  Returns 0 where it has none. */
int ps2_cloud_layer_read(const u8 *ram, ps2_cloud_layer *layer);
/* The same for a mission whose briefing promises cirrus: there the game has none that one could fly up to, only some in the
   picture of its sky.  Returns 0 for all others.  Such clouds neither wet nor shake an aircraft, and hardly throw a shadow. */
int ps2_cloud_ice_read(const u8 *ram, ps2_cloud_layer *layer);
/* Every mission's briefing has a line such as "CLOUD 025% / 06000ft / (Cu)", which stays in the game's memory.  Returns 0 where
   there is none: training, and the maps for two players. */
int ps2_cloud_briefing_read(const u8 *ram, ps2_cloud_briefing *says);
/* Makes the game's map finer and smooth, two bytes for each place: how thick the layer is, and how high it swells up.
   `map` holds PS2_CLOUD_LEVELS sizes one behind the other, PS2_CLOUD_MAP_BYTES in all; `swell` is from ps2_cloud_swell, `few`
   from the layer: then only the thickest places have clouds.  With a `cover` from the layer they shrink or grow until they cover
   so much, and new ones come where `more`, from ps2_cloud_more, is high. */
#define PS2_CLOUD_MAP_BYTES (2u * (4u * PS2_CLOUD_MAP * PS2_CLOUD_MAP - 1u) / 3u)
void ps2_cloud_map(const u8 *game, const u8 *swell, const u8 *more, double cover, int few, u8 *map);
/* Opens gaps in a map made by that, where something hangs in the clouds that has to be found.  Returns how many; map: NULL: only that. */
int ps2_cloud_gaps(const u8 *ram, const ps2_cloud_layer *layer, u8 *map);
void ps2_cloud_swell(u8 *swell);            /* PS2_CLOUD_MAP squared bytes, the same for every map */
void ps2_cloud_more(u8 *more);              /* and so are these */
/* For clouds of ice in place of `swell`: streaks along its rows, the same for every mission.  And the limit above which there is
   a cloud, 0..1, so that they cover so much of the map, together with finer copies of it as in cloud_body.glsl. */
void ps2_cloud_ice(u8 *ice);
float ps2_cloud_ice_limit(const u8 *ice, double cover);
/* Fills the uniform block for a picture of w by h game pixels.  Returns how many metres ahead the layer begins in it,
   0 inside, and less than 0 if it is not to be seen. */
double ps2_cloud_view(const ps2_cloud_layer *layer, const ps2_cloud_camera *cam,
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
    int any;
    int snow;                   /* set by the caller: these clouds hold snow, which leaves everything dry */
    float falls;                /* set by the caller: how hard it rains here outside of the clouds, 0..1 */
    int held;                   /* set by the caller: the scene stands still, as in a pause, and the rain with it */
    float shower;               /* `falls`, followed within a second */
    double toward[3];           /* where the rain comes from, seen from the aircraft; length 1 */
    double through;             /* metres that it has come nearer, up to 4096 */
    float flakes;               /* 0..1, how hard it snows around it; that comes the same way */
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
    float up[4];                /* upwards in the world; w: how hard it snows */
    float oil[4];               /* of an aircraft that was shot down (ps2_wreck.h): how much of it, for how many seconds,
                                   a number of its own; w: 1 on the canopy, 0 on the lens of a camera outside */
    float rain[4];              /* where the rain in the air comes from; w: how hard it rains */
    float fall[4];              /* across that; w: how far it has come, in metres */
    float air[4];               /* x: how dense the cloud around it is; y: how much of the water on the lens is from one */
} ps2_glass_uniform;

/* `map` and `noise`: the values of ps2_cloud_map and ps2_cloud_noise.  Moves the flight on to this frame. */
void ps2_cloud_fly(ps2_cloud_flight *f, const ps2_cloud_layer *layer, const u8 *map, const u8 *noise,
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
