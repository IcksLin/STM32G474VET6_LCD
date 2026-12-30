/* Host check. Link tarot_motion.c, FusionAhrs.c, FusionBias.c and libm. */
#include "tarot_motion.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static TarotPose pose;
static const ImuSample flat = {.az = 8192};

#define CHECK(cond) do { if (!(cond)) { \
    fprintf(stderr, "motion line %d: %s (x=%g y=%g ready=%d)\n", __LINE__, \
            #cond, (double)pose.x, (double)pose.y, pose.ready); exit(1); \
} } while (0)

static int step(ImuSample s, float dt)
{
    int event = TarotMotion_Update(&s, dt, &pose);
    CHECK(fabsf(pose.x) <= 1.0f && fabsf(pose.y) <= 1.0f);
    return event;
}

static int repeat(ImuSample s, int count)
{
    int n = 0;
    while (count-- > 0) n += step(s, 0.01f);
    return n;
}

static void start(ImuSample rest)
{
    TarotMotion_Reset();
    TarotMotion_Center();
    CHECK(!repeat((ImuSample){0}, 10) && !pose.ready);
    CHECK(!repeat(rest, 35) && pose.ready);
    CHECK(fabsf(pose.x) < 0.01f && fabsf(pose.y) < 0.01f);
}

static void tilt(ImuSample rest)
{
    start(rest);
    ImuSample s = rest;
    /* Rotate about local Y at 50 degrees/s for 0.5 s. Independently
     * synthesise the gravity vector in the rotating sensor coordinates. */
    float seconds = 0.0f;
    for (int i = 0; i < 50; ++i) {
        float dt = i % 2 ? 0.012f : 0.008f;
        seconds += dt;
        float r = seconds * 50.0f * 0.01745329252f;
        s.ax = (int16_t)lroundf(rest.ax * cosf(r) - rest.az * sinf(r));
        s.az = (int16_t)lroundf(rest.ax * sinf(r) + rest.az * cosf(r));
        s.gy = 1640;
        float last = pose.x;
        CHECK(!step(s, dt));
        CHECK(pose.x >= last - 0.002f && pose.x <= last + 0.05f);
        if (i == 24) CHECK(pose.x > 0.30f && pose.x < 0.53f);
    }
    s.gy = 0;
    CHECK(!repeat(s, 35));
    CHECK(pose.x > 0.96f && fabsf(pose.y) < 0.03f);
    TarotMotion_Center();
    CHECK(!repeat(s, 1) && pose.ready);
    CHECK(fabsf(pose.x) < 0.01f && fabsf(pose.y) < 0.01f);
}

static void gesture(ImuSample turn)
{
    start(flat);
    /* One spike and alternating impulse noise must not look like a turn. */
    CHECK(!repeat(turn, 1) && !repeat(flat, 20));
    ImuSample reverse = {.gx = -turn.gx, .gy = -turn.gy, .gz = -turn.gz};
    for (int i = 0; i < 20; ++i) CHECK(!step(i % 2 ? turn : reverse, 0.01f));
    CHECK(!repeat(flat, 40));
    CHECK(repeat(turn, 12) == 1);
    TarotMotion_Center();
    CHECK(!repeat(reverse, 120));  /* sustained spin past cooldown */
    CHECK(!repeat(flat, 6) && !repeat(turn, 12)); /* incomplete release */
    CHECK(!repeat(flat, 90));
    CHECK(repeat(reverse, 12) == 1);
}

int main(void)
{
    tilt(flat);
    tilt((ImuSample){.az = -8192});
    tilt((ImuSample){.ax = 8192});
    tilt((ImuSample){.ax = -8192});
    tilt((ImuSample){.ay = 8192});
    tilt((ImuSample){.ay = -8192});
    tilt((ImuSample){.ax = 4096, .ay = 4096, .az = -5793});

    /* Static gyro offset on a vertical installation includes unobservable
     * heading. An initial stationary estimate prevents accumulated drift. */
    ImuSample biased = {.ay = 8192, .gx = 17, .gy = 38, .gz = -10};
    start(biased);
    CHECK(!repeat(biased, 2000));
    CHECK(fabsf(pose.x) < 0.02f && fabsf(pose.y) < 0.02f);
    CHECK(!step(flat, 0.0f) && !step(flat, -1.0f) && !step(flat, NAN));
    CHECK(!TarotMotion_Update(NULL, 0.01f, &pose));
    CHECK(!TarotMotion_Update(&flat, 0.01f, NULL));

    start(flat);
    CHECK(!repeat((ImuSample){.gx = 1640}, 50));
    CHECK(pose.y < -0.80f && fabsf(pose.x) < 0.01f);
    start(flat);
    CHECK(!repeat((ImuSample){.az = 8192, .gz = 3280}, 400));
    CHECK(fabsf(pose.x) < 0.01f && fabsf(pose.y) < 0.01f);
    CHECK(!repeat((ImuSample){.ax = 16000, .az = 8192}, 100));
    CHECK(fabsf(pose.x) < 0.01f && fabsf(pose.y) < 0.01f);

    /* An 8-degree tilt missed by the gyro is inside the AHRS rejection
     * threshold. Gravity feedback must eventually correct the estimate. */
    start(flat);
    CHECK(!repeat((ImuSample){.ax = -1140, .az = 8112}, 500));
    CHECK(pose.x > 0.24f && pose.x < 0.36f && fabsf(pose.y) < 0.01f);

    TarotMotion_Reset();
    CHECK(!repeat((ImuSample){.az = 8192, .gz = 656}, 110) && pose.ready);
    CHECK(!repeat((ImuSample){.az = 8192}, 100));
    CHECK(fabsf(pose.x) < 0.01f && fabsf(pose.y) < 0.01f);

    gesture((ImuSample){.gx = 9840});
    gesture((ImuSample){.gy = -9840});
    gesture((ImuSample){.gz = 9840});
    gesture((ImuSample){.gx = 6000, .gz = 6000});
    gesture((ImuSample){.gy = 32767});
    puts("Motion OK: 7 poses, dynamic tilt, centre, bias, twist, 5 flick scenarios");
    return 0;
}
