#ifndef PS2_LAND_H
#define PS2_LAND_H

/* The land beyond the reach of AC4's own ground.  The game draws its map only up to 12.2 km and
   hides the end of it in haze.  All of the map is in its memory, though: heights, and which
   picture lies on which tile.  This reads it (SLUS-20152), for land.vert and land.frag. */

#include "ps2_cloud.h"
#include "ps2_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_LAND_SIDE 256       /* tiles on a side of the map, 2048 game units (416 m) each */
#define PS2_LAND_BESIDE 64      /* tiles beyond it on each side: the outermost ones go on for ever */
#define PS2_LAND_BLOCK 16       /* tiles on a side of a block */
#define PS2_LAND_ROW ((PS2_LAND_SIDE + 2 * PS2_LAND_BESIDE) / PS2_LAND_BLOCK)
#define PS2_LAND_BLOCKS (PS2_LAND_ROW * PS2_LAND_ROW)
#define PS2_LAND_TEXELS 16      /* on a side of a tile's picture, as the game has them far away */
#define PS2_LAND_LAYERS 1024    /* different pictures at most */

/* One tile with land on it, as the vertex shader reads it. */
typedef struct {
    s16 x, z;                   /* place on the map, east and north; the origin of the world is at 128, 128 */
    u8 high[4];                 /* of its corners, in steps of 80 units: x z, x+1 z, x z+1, x+1 z+1 */
    u16 layer, turned;          /* its picture; 1: mirrored along x, 2: along z */
} ps2_land_tile;

typedef struct { u32 first, count; u32 top; } ps2_land_block;       /* its tiles, and the highest corner */

typedef struct {
    u32 tiles, layers;
    ps2_land_tile *tile;        /* room for all of them, allocated once */
    u8 *texels;                 /* RGBA, layer after layer; alpha: 255 land, 128 water */
    ps2_land_block block[PS2_LAND_BLOCKS];
} ps2_land;

/* A number that differs from map to map, or 0 if there is none.  Cheap enough for every picture. */
u64 ps2_land_sign(const u8 *ram);
/* Reads the map.  Returns 0 if there is none or it makes no sense. */
int ps2_land_read(const u8 *ram, ps2_land *land);
/* The same pictures at half the size: `side` texels on a side of `from`, layer after layer. */
void ps2_land_halve(const u8 *from, u32 side, u32 layers, u8 *to);
/* How far ahead the game draws its ground, in game units, or 0 without a map. */
double ps2_land_far(const u8 *ram);
/* The blocks this camera may see that reach further than `from` metres ahead, into `list`, which has
   room for PS2_LAND_BLOCKS.  Returns how many. */
u32 ps2_land_view(const ps2_land *land, const ps2_cloud_camera *cam, float w, float h, double from, u16 *list);
/* The game cuts the corners of its ground off to 1/16 of a pixel, so that they tremble, and hair-thin gaps
   open between tiles.  Puts one where it belongs, given the camera that drew it.  Returns 0, and leaves
   it alone, if it is not a corner on the map. */
int ps2_land_settle(const ps2_cloud_camera *cam, float *x, float *y, float q);
/* Whether this camera drew the picture: how many of the ground's corners are then on the map, out of some
   512.  With the right one it is all but those where the game cut a tile off, with another next to none. */
u32 ps2_land_fits(const ps2_cloud_camera *cam, const ps2_sea_point *corner, u32 n);
/* It looks at only so many of n. */
u32 ps2_land_tested(u32 n);
/* The same when so little of the ground is in view that the game cut off every tile: no corner is on the map then, but
   each still lies on the ground.  How many do with this camera; over the sea all do whichever way it has gone sideways. */
u32 ps2_land_lies(const u8 *ram, const ps2_cloud_camera *cam, const ps2_sea_point *corner, u32 n);
/* What lies at one place, metres east and north, just as the game draws it close by: how high, which way it faces (east,
   north, up), its colour around there, 0..1, and whether it is water. */
typedef struct { float high, way[3], colour[3]; int water; } ps2_land_spot;
/* The shape of the whole map: places half a tile apart, row after row from the south, each from the west: how high it is, in
   metres, and how bright its picture is around there, 0..1, or -1 where that is water.  Returns 0 if there is no map. */
#define PS2_LAND_PLACES (2 * PS2_LAND_SIDE)
int ps2_land_shape(const u8 *ram, float *high, float *bright);
/* Returns 0 if there is no map. */
int ps2_land_at(const u8 *ram, double east, double north, ps2_land_spot *s);
/* Whether the ground is built over, with streets, roofs or runways, for each of the PS2_LAND_BUILT tiles on a side that lie around a place, metres east
   and north: 0 in open country; else 1, and to that what part of a right angle the streets are turned from the east to the north, and PS2_LAND_HOUSES where
   houses stand along them; or 3 where it is night and lamps light them.  Below 0, and else the same: the country near a town that has houses, where some
   stand by themselves.  That of the tile x, z of the map is at z % PS2_LAND_BUILT * PS2_LAND_BUILT +
   x % PS2_LAND_BUILT.  map: its number in the game. */
#define PS2_LAND_BUILT 16
#define PS2_LAND_HOUSES 4
void ps2_land_built(const u8 *ram, u32 map, double east, double north, float *built);
/* Whether there is wood on that map although hardly anything there is green.  1: all that is dark and brownish is, 2: what is as blue as it is green. */
int ps2_land_wooded(u32 map);
/* How bright a dot of a town's picture is at least, if it is a roof, 0 to 1, and from where on it is one for sure, a large and flat one. */
void ps2_land_roofs(u32 map, float *least, float *most);
/* Where there is none for all that: on its airfields, whose runways have such colours too.  One bit for each of the PS2_LAND_BARE x
   PS2_LAND_BARE tiles around a place: that of the tile x, z of the map is bit x % PS2_LAND_BARE of bare[z % PS2_LAND_BARE]. */
#define PS2_LAND_BARE 32
void ps2_land_bare(u32 map, double east, double north, u32 *bare);
/* The game's picture of the tile x, z of the map, as the ground has it close by and the way it lies there: PS2_LAND_DOTS rows from south to north, each from west
   to east, 4 bytes for a dot, the last of them as in ps2_land.texels.  row: bytes from one to the next.  Returns 0 if there is none. */
#define PS2_LAND_DOTS 64
int ps2_land_ground(const u8 *ram, s32 x, s32 z, u8 *to, u32 row);

#ifdef __cplusplus
}
#endif
#endif
