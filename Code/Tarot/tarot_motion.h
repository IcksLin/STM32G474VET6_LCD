#ifndef TAROT_MOTION_H
#define TAROT_MOTION_H

#include "imu660ra.h"

/* Screen-normal displacement relative to the last centre. +Y rotation
 * increases x, +X rotation decreases y. Each component is in [-1, 1]. */
typedef struct { float x, y; int ready; } TarotPose;

/* Single main-loop instance. Reset on sensor initialisation or reconnect.
 * Hold still for the first 24 samples if possible to estimate gyro offsets. */
void TarotMotion_Reset(void);

/* Make the current orientation neutral without discarding gyro calibration.
 * The next update publishes the centred pose. Safe before ready. */
void TarotMotion_Center(void);

/* Call once per fresh 100 Hz sample with elapsed seconds. Returns 1 on the
 * leading edge of a wrist flick, 0 otherwise. No sensor or display I/O. */
int TarotMotion_Update(const ImuSample *s, float dt, TarotPose *pose);

#endif
