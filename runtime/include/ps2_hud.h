#ifndef PS2_HUD_H
#define PS2_HUD_H

/* AC4's flight display, drawn as small as Ace Combat 8 draws its own.

   ps2_hle_hud.c knows the parts of the display and leaves a note in front of what each of them
   draws; the renderer (hud_part() in ps2_gs.c) goes by it.  The note travels between the
   game's own packets, as a write to register 0x0F, which does nothing on the console, and
   holds until the next one.  Nothing in here reads the game's memory. */

#include "ps2_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PS2_HUD_NOTE 0x0Fu          /* the register */

/* Measured in pictures of both games: the way from SPEED to ALT, the digits, the rows and the
   captions of AC4 take 1.39 times as much of the picture as those of Ace Combat 8.  The radar
   and the picture of the aircraft are as large there as here and keep their size. */
#define PS2_HUD_SIZE 0.72f

typedef struct {
    int x, y;           /* the point that keeps its place: the GS's own coordinates, sixteenths of a pixel */
    int still;          /* the column that keeps its place when a wide picture takes the HUD back to its shape */
    float size;         /* 1: as large as the game draws it, 0: not at all */
    int placed;         /* it is already where it belongs, whatever else is said here */
    int target;         /* the point is one of the game's objects: this is its frame, or stands beside it */
} ps2_hud_note;

/* In place of a note, around the windows in the middle: the pause menu, what opens from it, and the like.  They stay
   as large as the game draws them, and nothing in them is taken for a part of the display or a mark at a target. */
#define PS2_HUD_WINDOW (0xBull << 60)

u64 ps2_hud_write(const ps2_hud_note *n);
int ps2_hud_read(u64 v, ps2_hud_note *n);           /* 0: this is no note, the game draws as it likes */

/* x becomes x * scale[0] + move[0], and y likewise.  Pixels of the frame, with the middle of
   its first pixel at 0.5; off: the GS's offset, in pixels; squeeze: how much narrower the HUD is
   drawn because the picture is wide. */
void ps2_hud_fit(const ps2_hud_note *n, float off_x, float off_y, float squeeze, float scale[2], float move[2]);

/* A line as the GS draws it: from the pixel it starts in up to the one it ends in, without
   that one, so that lines that follow each other never cover a pixel twice.  It is as thick in every
   direction as a row of the picture is high; pixel: how wide a pixel is against its height.
   The corners go round: two at the start, two at the end. */
void ps2_hud_line(const float a[2], const float b[2], float pixel, float corner[4][2]);

/* The pitch ladder: its steps must stay on the real horizon, so they get shorter but not closer.  p is a point
   seen from where the nose points, in pixels, roll in radians, pixel as above.  Returns how far
   up or down the ladder it is, in rows. */
float ps2_hud_rung(float p[2], float roll, float pixel, float size);

#ifdef __cplusplus
}
#endif
#endif
