/* Checks the cameras (ps2_camera.c) on made-up flights: turns there and back, a hard turn, a
   roll, more thrust, a look to the side, a pause, a new flight, everything that shakes
   the picture, with what must not, and the view of an own aircraft that is lost. */
#include "ps2_camera.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#define FRAME (1.0 / 59.94)
#define RAD 0.017453292519943
static int wrong;
#define CHECK(x, ...) do { if (!(x)) { if (wrong++ < 12) { printf(__VA_ARGS__); putchar('\n'); } } } while (0)

/* An aircraft that turns about its own axes. */
typedef struct { double m[3][3], at[3], speed; float turn[3], where[3]; } craft;

static void begin(craft *a, double speed) {
    float level[3] = { 0.1f, 0.7f, 0.2f };
    memset(a, 0, sizeof *a);
    ps2_camera_axes(level, a->m);
    a->speed = speed;
}

static void fly(ps2_camera *c, craft *a, double pitch, double yaw, double roll, double push) {     /* degrees a second; km/h in a second */
    float by[3] = { (float)(pitch * FRAME * RAD), (float)(yaw * FRAME * RAD), (float)(roll * FRAME * RAD) };
    double e[3][3], r[3][3];
    int i, k;
    ps2_camera_axes(by, e);
    for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) r[i][k] = a->m[i][0] * e[0][k] + a->m[i][1] * e[1][k] + a->m[i][2] * e[2][k];
    memcpy(a->m, r, sizeof r);
    a->speed += push / 3.6 * FRAME;
    for (i = 0; i < 3; i++) { a->at[i] += a->m[i][2] * a->speed * FRAME * 4.92; a->where[i] = (float)a->at[i]; }
    ps2_camera_turn(a->m, a->turn);
    ps2_camera_step(c, a->where, a->turn, (float)a->speed);
}

static double gap(double a[3][3], double b[3][3]) {
    double most = 0;
    for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) most = fmax(most, fabs(a[i][k] - b[i][k]));
    return most;
}

/* How far the picture is thrown about in `frames`: the most, and how much of it lies from one frame to the next. */
static void shaking(ps2_camera *c, craft *a, int view, int frames, int body, double most[2], double *steps, double push) {
    ps2_camera_pose p;
    double before = 0, sum = 0, all = 0;
    most[0] = most[1] = 0;
    for (int n = 0; n < frames; n++) {
        const float *s;
        fly(c, a, 0, 0, 0, push);
        ps2_camera_look_at(c, view, &p);
        s = body ? p.body : p.world;
        most[0] = fmax(most[0], fabs(s[0]));
        most[1] = fmax(most[1], fabs(s[1]));
        sum += fabs(s[1] - before);
        all += fabs(s[1]);
        before = s[1];
    }
    if (steps) *steps = all > 0 ? sum / all : 0;
}

static double nothing(ps2_camera *c, craft *a) {        /* no shaking at all in any view? */
    double most = 0, m[2];
    for (int v = 0; v < 3; v++) for (int b = 0; b < 2; b++) {
        shaking(c, a, v, 30, b, m, NULL, 0);
        most = fmax(most, fmax(m[0], m[1]));
    }
    return most;
}

int main(void) {
    static ps2_camera c;
    ps2_camera_pose p, q;
    craft a;
    double m[2], steps, r[3][3], s[3][3], x[3][3];
    float t[3], none[3] = { 0 }, still[2] = { 0 };
    int n, i, k;

    /* turns: there and back, also straight up; and the axes are the game's */
    for (n = 0; n < 4000; n++) {
        float u[3] = { (float)((n % 181 - 90) * RAD), (float)((n * 7 % 361 - 180) * RAD), (float)((n * 13 % 361 - 180) * RAD) };
        ps2_camera_axes(u, r);
        ps2_camera_turn(r, t);
        ps2_camera_axes(t, s);
        CHECK(gap(r, s) < 2e-6, "turn %g %g %g comes back wrong by %g", u[0], u[1], u[2], gap(r, s));
    }
    t[0] = 0.3f; t[1] = t[2] = 0;
    ps2_camera_axes(t, r);
    CHECK(r[1][2] < -0.29, "nose up is not up");
    t[0] = 0; t[1] = 0.3f;
    ps2_camera_axes(t, r);
    CHECK(r[0][2] > 0.29, "yaw to the right is not to the right");
    t[1] = 0; t[2] = 0.3f;
    ps2_camera_axes(t, r);
    CHECK(r[1][0] > 0.29, "roll to the right does not lower the right wing");

    /* a camera bent in the aircraft's axes: the same as adding the angles when it looks ahead */
    {
        float look[3] = { 0.4f, 1.1f, -0.7f }, ship[3] = { 0.4f, 1.1f, -0.7f }, by[3] = { 2, 0, 0 }, shake[2] = { 0.5f, 0 };
        memcpy(t, look, sizeof t);
        ps2_camera_bend(t, ship, none, still);
        CHECK(!memcmp(t, look, sizeof t), "nothing to bend, and it still changes");
        ps2_camera_axes(t, r);
        ps2_camera_bend(t, ship, by, shake);
        ps2_camera_axes(t, s);
        for (i = 0; i < 3; i++) for (k = 0; k < 3; k++) x[i][k] = r[0][i] * s[0][k] + r[1][i] * s[1][k] + r[2][i] * s[2][k];
        CHECK(fabs(asin(-x[1][2]) / RAD - 2.5) < 1e-3 && fabs(x[0][2]) < 1e-5, "bent by %g degrees instead of 2.5", asin(-x[1][2]) / RAD);
        look[1] += (float)(90 * RAD);           /* looks to the right wing: the nose going up is a roll there */
        memcpy(t, look, sizeof t);
        ps2_camera_bend(t, ship, by, still);
        ps2_camera_axes(look, r);
        ps2_camera_axes(t, s);
        CHECK(gap(r, s) > 0.01, "a look to the side is not bent");
    }

    /* the game's own smoothing, made slower: an eighth of the way in a frame, plus what is added */
    {
        double now = 0, want = 1.4, twin;
        for (n = 0; n < 15; n++) now += 0.125 * remainder(want + ps2_camera_slower((float)now, (float)want, 0.245f) - now, 2 * M_PI);
        twin = want * (1 - exp(-15 * FRAME / 0.245));
        CHECK(fabs(now - twin) < 0.002, "look angle after a quarter of a second %g, not %g", now, twin);
        for (n = 0; n < 200; n++) now += 0.125 * remainder(want + ps2_camera_slower((float)now, (float)want, 0.245f) - now, 2 * M_PI);
        CHECK(fabs(now - want) < 0.002, "the look ends at %g, not at %g", now, want);
        now = 3.0;                              /* the short way round */
        for (n = 0; n < 200; n++) now += 0.125 * remainder(-3.0 + ps2_camera_slower((float)now, -3.0f, 0.245f) - now, 2 * M_PI);
        CHECK(fabs(remainder(now + 3.0, 2 * M_PI)) < 0.002 && now > 3.0, "the look takes the long way round: %g", now);
    }

    /* straight and level: everything in its place, and nothing shakes */
    begin(&a, 250);
    for (n = 0; n < 300; n++) fly(&c, &a, 0, 0, 0, 0);
    for (i = 0; i < 3; i++) {
        ps2_camera_look_at(&c, i, &p);
        CHECK(fabsf(p.down) + fabsf(p.left) + fabsf(p.away) + fabsf(p.head) + fabsf(p.lean) + fabsf(p.slide)
              + fabsf(p.lead[0]) + fabsf(p.lead[1]) + fabsf(p.lead[2]) < 0.02f, "view %d is not at rest in straight flight", i);
    }
    CHECK(nothing(&c, &a) == 0, "it shakes in straight flight");

    /* a hard turn, up to 32 degrees a second in 0.8: outside the aircraft sinks as in the recording,
       about 10 degrees after four seconds, and comes back; from the seat the
       nose moves ahead of the head, at most 2.5 degrees, and the head catches up in the turn */
    {
        double high = 0, last = 0, jerk = 0, low = 0, at_half = 0, at_mid = 0, at_end = 0, late = 0, before = 0;
        for (n = 0; n < 240; n++) {
            fly(&c, &a, 32 * fmin(1, n * FRAME / 0.8), 0, 0, 0);
            ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &p);
            ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &q);
            jerk = fmax(jerk, fmax(fabs(p.down - last), fabs(q.head - before)));
            last = p.down; before = q.head;
            low = fmin(low, q.head);
            if (n == 30) at_half = p.down;
            if (n == 96) at_mid = p.down;
            if (n == 125) late = q.head;
            high = fmax(high, p.down);
        }
        at_end = p.down;
        CHECK(fabs(at_half - 1.0) < 0.6 && fabs(at_mid - 5.6) < 0.8 && fabs(at_end - 9.6) < 0.8, "the aircraft sinks by %.1f, %.1f, %.1f degrees", at_half, at_mid, at_end);
        CHECK(low < -0.7 && low >= -2.5, "the head gives way by %.2f degrees", low);
        CHECK(fabs(late) < 0.05, "the head has not caught up: %.2f", late);
        CHECK(jerk < 0.13, "a jump of %.2f degrees in one frame", jerk);
        CHECK(p.lead[0] > 1 && p.lead[0] < 2, "the camera does not look into the turn");
        high = 0;
        for (n = 0; n < 60; n++) { fly(&c, &a, 0, 0, 0, 0); ps2_camera_look_at(&c, PS2_CAMERA_NOSE, &q); high = fmax(high, q.head); }
        CHECK(high > 1, "no movement of the head at the end of a turn");
        for (n = 0; n < 600; n++) fly(&c, &a, 0, 0, 0, 0);
        ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &p);
        CHECK(fabsf(p.down) < 0.2f, "the aircraft does not come back: %.2f", p.down);
        for (n = 0; n < 300; n++) fly(&c, &a, 200, 90, 0, 0);
        ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &p);
        CHECK(p.down <= 13.5f && p.left <= 9.0f, "the aircraft leaves the picture: %.1f %.1f", p.down, p.left);
        for (n = 0; n < 900; n++) fly(&c, &a, 0, 0, 0, 0);
    }

    /* a roll to the right: outside the picture lags behind it, in the cockpit the cockpit leans to
       that side and moves there; the left is the mirror image */
    for (k = -1; k <= 1; k += 2) {
        for (n = 0; n < 90; n++) fly(&c, &a, 0, 0, 125 * k, 0);
        ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &p);
        ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &q);
        CHECK(p.lead[2] * k < -6.5f && p.lead[2] * k > -8.5f, "roll: the camera turns by %.1f", p.lead[2]);
        CHECK(p.left * k < -0.6f && p.left * k > -1.2f, "roll: the aircraft moves by %.2f", p.left);
        CHECK(q.lean * k > 3.5f && q.lean * k < 5.5f && q.slide * k > 1.0f && q.slide * k < 1.8f, "roll: the cockpit leans by %.1f and moves by %.1f", q.lean, q.slide);
        ps2_camera_look_at(&c, PS2_CAMERA_NOSE, &q);
        CHECK(q.lean == 0 && q.slide == 0, "without a cockpit there is nothing to lean");
        for (n = 0; n < 420; n++) fly(&c, &a, 0, 0, 0, 0);
    }

    /* the distance outside goes by the lever, not by the speed */
    for (n = 0; n < 135; n++) fly(&c, &a, 0, 0, 0, 170);
    for (n = 0; n < 120; n++) fly(&c, &a, 0, 0, 0, -180);
    ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &p);
    CHECK(p.away == 0, "without the lever the distance changes by %.2f", p.away);
    for (n = 0; n < 200; n++) fly(&c, &a, 0, 0, 0, 0);
    CHECK(nothing(&c, &a) == 0, "it shakes without a reason");

    /* the engine presses the pilot back, the afterburner ends with the pilot further forward than before,
       the brake throws the pilot forward; all of it slowly, and only in the cockpit.  Outside the camera does the same */
    {
        double least = 0, was = 0, step = 0, at_two = 0, at_five = 0, over = 0, away = 0, before = 0, jump = 0, close = 0;
        for (n = 0; n < 480; n++) {
            float lever = 0.5f + 0.01f * (float)(n < 50 ? n : 50);
            ps2_camera_engine(&c, lever, n >= 80);
            fly(&c, &a, 0, 0, 0, 0);
            ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &p);
            least = fmin(least, p.reach); step = fmax(step, fabs(p.reach - was)); was = p.reach;
            ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &q);
            away = fmax(away, q.away); jump = fmax(jump, fabs(q.away - before)); before = q.away;
            if (n == 120) at_two = was;
            if (n == 300) at_five = was;
        }
        CHECK(at_two < -0.019 && least >= -0.025, "full power: the pilot moves back by %.1f cm, at most %.1f", -100 * at_two, -100 * least);
        CHECK(at_five > 0.008 && fabs(was - 0.021) < 1e-6, "afterburner: the pilot moves forward by %.1f cm, in the end %.1f", 100 * at_five, 100 * was);
        ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &p);
        ps2_camera_look_at(&c, PS2_CAMERA_NOSE, &q);
        CHECK(p.reach == 0 && q.reach == 0, "without a cockpit the pilot has nothing to move in");
        CHECK(away > 0.12 && away <= 0.16, "full power: the aircraft runs ahead by %.2f of the distance", away);
        CHECK(fabs(p.away + 0.10) < 1e-6 && q.away == 0, "afterburner: the camera ends %.2f closer", -p.away);
        for (n = 0; n < 240; n++) {
            ps2_camera_engine(&c, 0.5f, 0);
            fly(&c, &a, 0, 0, 0, 0);
            ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &p);
            step = fmax(step, fabs(p.reach - was)); was = p.reach;
        }
        CHECK(fabs(was) < 1e-4, "the pilot stays %.2f cm away from the seat", 100 * was);
        for (n = 0; n < 300; n++) {
            ps2_camera_engine(&c, n < 200 ? 0.0f : 0.5f, 0);
            fly(&c, &a, 0, 0, 0, 0);
            ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &p);
            over = fmax(over, p.reach); step = fmax(step, fabs(p.reach - was)); was = p.reach;
            ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &q);
            close = fmin(close, q.away); if (n) jump = fmax(jump, fabs(q.away - before)); before = q.away;
        }
        CHECK(over > 0.024 && over <= 0.028, "the brake: the pilot moves forward by %.1f cm", 100 * over);
        CHECK(close < -0.15 && close >= -0.18, "the brake: the aircraft comes closer by %.2f", -close);
        CHECK(step < 0.0005 && jump < 0.004, "the pilot jumps by %.2f cm in one frame, the camera by %.3f", 100 * step, jump);
        for (n = 0; n < 300; n++) { ps2_camera_engine(&c, NAN, 0); fly(&c, &a, 0, 0, 0, 0); }
        ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &p);
        CHECK(fabsf(p.reach) < 1e-4f, "a lever that is not a number moves the pilot by %.2f cm", 100 * p.reach);
    }

    /* clouds: smooth, more to the side, the cockpit twice as much as the world, less outside */
    begin(&a, 250);
    for (n = 0; n < 200; n++) fly(&c, &a, 0, 0, 0, 0);
    ps2_camera_cloud(&c, 1);
    for (n = 0; n < 30; n++) fly(&c, &a, 0, 0, 0, 0);
    shaking(&c, &a, PS2_CAMERA_COCKPIT, 600, 1, m, &steps, 0);
    CHECK(m[1] > 0.2 && m[1] < 0.5 && m[0] < 0.6 * m[1], "cloud: the cockpit shakes by %.2f up, %.2f sideways", m[0], m[1]);
    CHECK(steps < 1.05, "the shaking is not smooth: %.2f of it from one frame to the next", steps);
    ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &p);
    CHECK(fabsf(p.world[1] - 0.5f * p.body[1]) < 1e-6f, "the world does not shake half as much");
    ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &q);
    CHECK(q.world[1] == q.body[1] && fabsf(q.body[1]) < 0.4f * fabsf(p.body[1]), "outside it must be less, and the same for world and aircraft");
    steps = m[1];
    ps2_camera_cloud(&c, 0.25f);                /* a thin veil: more than half of that */
    for (n = 0; n < 60; n++) fly(&c, &a, 0, 0, 0, 0);
    shaking(&c, &a, PS2_CAMERA_COCKPIT, 600, 1, m, NULL, 0);
    CHECK(m[1] > 0.4 * steps && m[1] < 0.95 * steps, "a thin cloud shakes by %.2f, a thick one by %.2f", m[1], steps);
    ps2_camera_cloud(&c, 0);
    for (n = 0; n < 90; n++) fly(&c, &a, 0, 0, 0, 0);
    CHECK(nothing(&c, &a) < 1e-3, "it goes on shaking after the cloud");

    /* an explosion: after a moment, up and down, about 0.4 seconds; not from far away */
    {
        int first = -1, over = 0;
        double most = 0, way = 0;
        ps2_camera_blast(&c, 400, 1);
        for (n = 0; n < 90; n++) {
            fly(&c, &a, 0, 0, 0, 0);
            ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &p);
            if (fabsf(p.world[0]) > 0.01f) { if (first < 0) first = n; over = n; }
            most = fmax(most, fabs(p.world[0]));
            way = fmax(way, fabs(p.world[1]));
        }
        CHECK(first >= 12 && first <= 18 && over - first >= 18 && over - first <= 40, "explosion: from frame %d to %d", first, over);
        CHECK(most > 0.12 && most < 0.2 && way < 1e-3, "explosion: %.2f degrees up and down, %.2f sideways", most, way);
        ps2_camera_blast(&c, 400, 1);
        ps2_camera_blast(&c, 402, 1);       /* the missile, and what it hits */
        for (way = 0, n = 0; n < 90; n++) {
            fly(&c, &a, 0, 0, 0, 0);
            ps2_camera_look_at(&c, PS2_CAMERA_BEHIND, &p);
            way = fmax(way, fabs(p.world[0]));
        }
        CHECK(fabs(way - most) < 1e-6, "one explosion heard twice shakes %.2f instead of %.2f", way, most);
        for (n = 0; n < 40; n++) ps2_camera_blast(&c, 50, 1);       /* many at once */
        shaking(&c, &a, PS2_CAMERA_COCKPIT, 60, 1, m, NULL, 0);
        CHECK(m[0] < 1.7, "many explosions: %.2f degrees", m[0]);
        for (n = 0; n < 60; n++) fly(&c, &a, 0, 0, 0, 0);
        ps2_camera_blast(&c, 3000, 1);
        CHECK(nothing(&c, &a) < 1e-3, "an explosion three kilometres away shakes the picture");
    }

    /* hits: one after the other are one shaking; too slow to fly; wheels on the ground, no stall there */
    ps2_camera_blow(&c, 0.9f);
    shaking(&c, &a, PS2_CAMERA_COCKPIT, 40, 1, m, NULL, 0);
    CHECK(fmax(m[0], m[1]) > 0.3 && fmax(m[0], m[1]) < 1, "a hit: %.2f %.2f", m[0], m[1]);
    for (n = 0; n < 60; n++) { ps2_camera_blow(&c, 0.9f); fly(&c, &a, 0, 0, 0, 0); }
    shaking(&c, &a, PS2_CAMERA_COCKPIT, 40, 1, m, NULL, 0);
    CHECK(m[0] < 1.7 && m[1] < 1.7, "a burst of hits: %.2f %.2f", m[0], m[1]);
    for (n = 0; n < 60; n++) fly(&c, &a, 0, 0, 0, 0);
    ps2_camera_stall(&c, 1);
    shaking(&c, &a, PS2_CAMERA_COCKPIT, 300, 1, m, NULL, 0);
    CHECK(m[0] > 0.25 && m[0] < 0.8, "too slow to fly: %.2f", m[0]);
    ps2_camera_ground(&c, 0.1f);
    for (n = 0; n < 60; n++) fly(&c, &a, 0, 0, 0, 0);
    shaking(&c, &a, PS2_CAMERA_COCKPIT, 300, 1, m, NULL, 0);
    CHECK(m[0] < 0.05, "slow on the ground is no stall: %.2f", m[0]);
    ps2_camera_stall(&c, 0);
    ps2_camera_ground(&c, 0);

    /* the speed of sound: once, for two seconds */
    begin(&a, 330);
    for (n = 0; n < 200; n++) fly(&c, &a, 0, 0, 0, 0);
    shaking(&c, &a, PS2_CAMERA_COCKPIT, 200, 1, m, NULL, 30);
    CHECK(m[0] > 0.05 && m[0] < 0.25, "the speed of sound: %.2f", m[0]);
    for (n = 0; n < 200; n++) fly(&c, &a, 0, 0, 0, 0);
    CHECK(nothing(&c, &a) < 1e-3, "it goes on shaking above the speed of sound");
    begin(&a, 780);                             /* very fast, but steady */
    for (n = 0; n < 200; n++) fly(&c, &a, 0, 0, 0, 0);
    CHECK(nothing(&c, &a) == 0, "it shakes because it is fast");

    /* a pause: nothing moves on; a new flight: nothing is left; and what is not a number is left out */
    ps2_camera_cloud(&c, 1);
    for (n = 0; n < 60; n++) fly(&c, &a, 30, 0, 100, 0);
    ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &p);
    for (n = 0; n < 100; n++) ps2_camera_step(&c, a.where, a.turn, (float)a.speed);
    ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &q);
    CHECK(!memcmp(&p, &q, sizeof p), "the camera moves while the game is paused");
    t[0] = NAN; t[1] = t[2] = 0;
    ps2_camera_step(&c, a.where, t, 200);
    ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &q);
    CHECK(!memcmp(&p, &q, sizeof p), "a turn that is not a number changes something");
    a.at[0] += 9000;
    fly(&c, &a, 0, 0, 0, 0);
    ps2_camera_look_at(&c, PS2_CAMERA_COCKPIT, &q);
    CHECK(q.head == 0 && q.lean == 0 && q.body[0] == 0 && q.body[1] == 0, "a new flight begins with what was left of the old one");

    /* lost: close by at first, further away soon, then slowly around and up; no jump; it shakes at once, and not for long */
    for (int dives = 0; dives < 2; dives++) {
        const float down = dives ? 1.0f : 0.6f, near = dives ? 65 : 40;
        ps2_camera_orbit o, was;
        double most = 0;
        ps2_camera_lost(0, down, &was);
        CHECK(fabsf(was.far - near) < 5 && was.around == 0 && was.shake[0] == 0, "it begins %.0f m away, %.0f degrees around", was.far, was.around);
        for (n = 1; n < 60 * 60; n++) {
            ps2_camera_lost((float)n / 60, down, &o);
            CHECK(o.far >= was.far && o.far - was.far < 5 && o.far < 130, "%.2f s: from %.0f to %.0f m away", n / 60.0, was.far, o.far);
            CHECK(fabsf(o.high - was.high) < 0.4f && o.high > 15 && o.high < 60, "%.2f s: from %.1f to %.1f degrees above", n / 60.0, was.high, o.high);
            CHECK(o.around >= was.around && o.around - was.around < 0.2f, "%.2f s: around from %.1f to %.1f", n / 60.0, was.around, o.around);
            if (n < 20) most = fmax(most, fabs(o.shake[0]));
            if (n > 70) CHECK(fabsf(o.shake[0]) + fabsf(o.shake[1]) < 1e-4f, "%.2f s: it still shakes", n / 60.0);
            if (n == 60) CHECK(o.far < near + 5, "after a second it is %.0f m away", o.far);
            if (n == 120) CHECK(o.far > 105 && o.high < 30, "after two seconds it is %.0f m away, %.0f degrees above", o.far, o.high);
            was = o;
        }
        CHECK(most > 0.6 && most < 1.5, "the blast shakes it by %.2f degrees", most);
        ps2_camera_lost(-1, down, &o);
        CHECK(o.far > 30 && o.shake[0] == 0, "before it is lost");
    }

    if (wrong) { printf("camera: %d checks failed\n", wrong); return 1; }
    puts("camera: turns, hard turn, roll, thrust, pilot, look, shaking, pause and loss as they should be");
    return 0;
}
