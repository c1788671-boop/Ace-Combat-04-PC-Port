#ifndef PS2_CAMERA_H
#define PS2_CAMERA_H

/* How AC4's cameras go with the aircraft, and what shakes them.  The game turns the outside
   camera by a fixed amount for every degree a second, holds the pilot's head still, and
   throws every view about at random, sixty times a second, whenever the controller rumbles.
   Here the outside camera hangs behind the aircraft and takes its time to follow, the
   pilot's head gives way when a turn begins or the engine pushes, and only what would really
   shake the aircraft shakes the picture.  Nothing in here reads the game's memory.

   Angles are degrees unless it says otherwise.  Axes: right, down, ahead; in the world east,
   down, north.  Turns: pitch (nose up), yaw (to the right), roll (right wing down). */

#include "ps2_runtime.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { PS2_CAMERA_NOSE, PS2_CAMERA_COCKPIT, PS2_CAMERA_BEHIND };    /* as the game counts them */

#define PS2_CAMERA_WAVES 6
#define PS2_CAMERA_NOD 27     /* frames, 0.45 seconds */

typedef struct {
    int any;
    float at[3], turn[3];           /* the aircraft in the last frame: game units, radians */
    float speed;                    /* metres a second */
    float rate[3];                  /* how it turns, degrees a second */
    float nod, nod2;                /* its pitching, softened twice */
    float given[2][PS2_CAMERA_NOD], head;   /* how the head gives way to a change of that */
    u32 turnstile;
    float high, aside, drift;       /* where the outside camera hangs, against its usual place */
    float lean, slide;              /* its rolling, as the cockpit follows it */
    float thrust;                   /* the lever: 0 idle, 1 all of it, less than 0 the air brake */
    float pressed[2], thrown[3];    /* the same as it is felt: back, and forward */
    int burner, burned;             /* does the afterburner burn, and did it in the last frame */
    float burning, forward;         /* seconds since that changed; how far everything has moved up for it, 0..1 */
    float swing[2][2];              /* two things that swing by themselves, unit size: now and before */
    float rough[2];                 /* how strong that is: up and down, sideways */
    float cloud, stall, ground, far_blast;          /* what makes it so, 0..1 */
    float fast;                     /* seconds since the speed of sound was passed, or less than 0 */
    struct { float wait, age, size, side; } wave[PS2_CAMERA_WAVES];     /* single blows */
    u32 seed;
} ps2_camera;

typedef struct {
    /* Outside: how far the aircraft is moved down and to the left in the picture; the share by
       which the camera is further away; how it is turned against the aircraft. */
    float down, left, away, lead[3];
    /* From the seat: how the head is turned against the aircraft (pitch), and how far the
       cockpit leans to the right and moves to the right in the picture. */
    float head, lean, slide;
    /* In the cockpit: how many metres the pilot has moved forward. */
    float reach;
    /* Up and sideways: the world, and the cockpit or the own aircraft. */
    float world[2], body[2];
} ps2_camera_pose;

/* Moves on by one frame of the game.  Nothing happens while the aircraft stands still (the
   game is paused); one that is suddenly elsewhere is a new flight. */
void ps2_camera_step(ps2_camera *c, const float at[3], const float turn[3], float metres_per_second);
void ps2_camera_look_at(const ps2_camera *c, int view, ps2_camera_pose *p);

/* Before each step: the thrust lever as the game has it, 0.5 idle, 1 all of it, less the air brake. */
void ps2_camera_engine(ps2_camera *c, float lever, int afterburner);

/* What shakes it.  The first four last until the next call; they fade in and out. */
void ps2_camera_cloud(ps2_camera *c, float dense);
void ps2_camera_stall(ps2_camera *c, float near);
void ps2_camera_ground(ps2_camera *c, float speed);
void ps2_camera_far_blast(ps2_camera *c, float strong);
void ps2_camera_blast(ps2_camera *c, float metres, float size);     /* an explosion */
void ps2_camera_blow(ps2_camera *c, float size);                    /* the aircraft is hit */

/* Turns of the game (radians) to its axes as columns, and back. */
void ps2_camera_axes(const float turn[3], double m[3][3]);
void ps2_camera_turn(double m[3][3], float turn[3]);
/* Turns a camera by `by` (pitch, yaw, roll) in the aircraft's axes, then by `shake` (up, sideways)
   in its own. */
void ps2_camera_bend(float turn[3], const float craft[3], const float by[3], const float shake[2]);

/* The game moves its look angle an eighth of the way in a frame.  What to add to where it should
   go so that this looks like `seconds` instead (all radians). */
float ps2_camera_slower(float now, float want, float seconds);
/* Goes to `want`, most of the way in `seconds`. */
float ps2_camera_ease(float now, float want, float seconds);

/* The own aircraft is lost, so many seconds ago.  The camera is close to it for a moment, then moves away and goes slowly
   around it and higher: how far away it is (metres), how high above it and how far around, and how it shakes.
   down: how much its nose points down, 0..1.  What dives into the ground explodes there and not further on, and the
   camera must not be in that, so it begins further away. */
typedef struct { float far, high, around, shake[2]; } ps2_camera_orbit;
void ps2_camera_lost(float seconds, float down, ps2_camera_orbit *o);

/* ps2_hle_camera.c, which puts this into the game.  From the picture: how dense the cloud around
   the camera is, 0..1. */
void ps2_hle_camera_attach(void);
void ps2_hle_camera_cloud(float inside);

#ifdef __cplusplus
}
#endif
#endif
