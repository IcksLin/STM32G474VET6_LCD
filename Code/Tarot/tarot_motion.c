#include "tarot_motion.h"
#include "FusionAhrs.h"
#include "FusionBias.h"
#include <math.h>

/* BMI270 in its own right-handed axes. Use the NWU/no-mag convention of
 * colorcard/26NUEDC-H, firmware/project/code/device/imu963ra_attitude.c. */
enum { SAMPLE_HZ = 100, CALIBRATION_SAMPLES = 24 };

typedef struct {
    FusionAhrs ahrs;
    FusionBias bias;
    FusionQuaternion inverseCentre;
    TarotPose pose;
    FusionVector sumAcc, sumGyro;
    unsigned quietSamples;
    float startupTime;
    FusionVector turn;
    unsigned fastSamples;
    float cooldown, releaseTime;
} Motion;

static Motion motion;

void TarotMotion_Reset(void)
{
    motion = (Motion){0};
    FusionBiasInitialise(&motion.bias);
    const FusionBiasSettings settings = {
        .sampleRate = SAMPLE_HZ, .stationaryThreshold = 2.0f, .stationaryPeriod = 1.5f
    };
    FusionBiasSetSettings(&motion.bias, &settings);
}

void TarotMotion_Center(void)
{
    if (!motion.pose.ready) return;
    FusionQuaternion q = FusionAhrsGetQuaternion(&motion.ahrs);
    motion.inverseCentre = (FusionQuaternion){.element = {
        q.element.w, -q.element.x, -q.element.y, -q.element.z
    }};
    motion.pose.x = motion.pose.y = 0.0f;
    motion.turn = FUSION_VECTOR_ZERO;
    motion.fastSamples = 0;
}

static void initialise(FusionVector acc)
{
    FusionAhrsSettings settings = {
        .sampleRate = SAMPLE_HZ, .convention = FusionConventionNwu,
        .gain = 0.0f, .gyroscopeRange = 1000.0f,
        .accelerationRejection = 10.0f, .magneticRejection = 10.0f,
        .recoveryTriggerPeriod = 5 * SAMPLE_HZ
    };
    FusionAhrsInitialise(&motion.ahrs);
    /* The no-mag startup ramp forces Earth heading to zero on every sample,
     * discontinuous at vertical pitch. Finish it with a zero-gain, no-motion
     * update because we initialise tilt analytically from measured gravity. */
    FusionAhrsSetSettings(&motion.ahrs, &settings);
    FusionAhrsUpdateNoMagnetometer(&motion.ahrs, FUSION_VECTOR_ZERO, FUSION_VECTOR_ZERO);
    settings.gain = 0.5f;
    FusionAhrsSetSettings(&motion.ahrs, &settings);

    const float y = acc.axis.y, z = acc.axis.z;
    const float yz = sqrtf(y*y + z*z);
    const float roll = yz > 0.0f ? 0.5f * atan2f(y, z) : 0.0f;
    const float pitch = 0.5f * atan2f(-acc.axis.x, yz);
    const float cr = cosf(roll), sr = sinf(roll), cp = cosf(pitch), sp = sinf(pitch);
    const FusionQuaternion initial = {.element = {cr*cp, sr*cp, cr*sp, -sr*sp}};
    FusionAhrsSetQuaternion(&motion.ahrs, initial);
    motion.pose.ready = 1;
    TarotMotion_Center();
}

static void calibrate(FusionVector acc, FusionVector gyro, float dt)
{
    motion.startupTime += dt;
    if (FusionVectorIsZero(acc) || FusionVectorNormSquared(gyro) > 5.0f * 5.0f) {
        motion.quietSamples = 0;
        motion.sumAcc = motion.sumGyro = FUSION_VECTOR_ZERO;
    } else {
        motion.sumAcc = FusionVectorAdd(motion.sumAcc, acc);
        motion.sumGyro = FusionVectorAdd(motion.sumGyro, gyro);
        if (++motion.quietSamples == CALIBRATION_SAMPLES) {
            const float scale = 1.0f / CALIBRATION_SAMPLES;
            FusionVector mean = FusionVectorScale(motion.sumGyro, scale);
            if (FusionVectorNormSquared(mean) < 2.5f * 2.5f)
                FusionBiasSetOffset(&motion.bias, mean);
            initialise(FusionVectorScale(motion.sumAcc, scale));
            return;
        }
    }
    /* A handheld start may never be perfectly still. Let FusionBias learn
     * later instead of accepting motion as a permanent gyro offset. */
    if (motion.startupTime >= 1.0f && !FusionVectorIsZero(acc)) initialise(acc);
}

static int flick(FusionVector gyro, float dt)
{
    const float speed2 = FusionVectorNormSquared(gyro);
    if (motion.cooldown > 0.0f || motion.releaseTime > 0.0f) {
        if (motion.cooldown > 0.0f) motion.cooldown -= dt;
        if (speed2 > 65.0f * 65.0f) motion.releaseTime = 0.15f;
        else motion.releaseTime -= dt;
        return 0;
    }
    /* Hysteresis and net rotation reject isolated spikes and vibration.
     * A long spin, or the return stroke of one flick, fires only once. */
    const float threshold = motion.fastSamples ? 155.0f : 210.0f;
    if (speed2 >= threshold * threshold) {
        motion.turn = FusionVectorAdd(motion.turn, FusionVectorScale(gyro, dt));
        if (++motion.fastSamples < 3 || FusionVectorNormSquared(motion.turn) < 14.0f * 14.0f)
            return 0;
        motion.cooldown = 0.75f;
        motion.releaseTime = 0.15f;
    }
    motion.turn = FUSION_VECTOR_ZERO;
    motion.fastSamples = 0;
    return motion.cooldown > 0.0f;
}

static float parallax(float value)
{
    /* Continuous dead zone near 0.4 degrees, full travel at 25 degrees. */
    float magnitude = (fabsf(value) - 0.007f) / (0.422618f - 0.007f);
    if (magnitude <= 0.0f) return 0.0f;
    if (magnitude > 1.0f) magnitude = 1.0f;
    return value < 0.0f ? -magnitude : magnitude;
}

int TarotMotion_Update(const ImuSample *s, float dt, TarotPose *pose)
{
    if (!pose) return 0;
    *pose = motion.pose;
    if (!s || !(dt > 0.0f) || !isfinite(dt)) return 0;
    if (dt > 0.05f) {
        /* One new sample cannot represent a whole communication gap. */
        dt = 1.0f / SAMPLE_HZ;
        motion.turn = FUSION_VECTOR_ZERO;
        motion.fastSamples = 0;
    }
    FusionVector acc = {.axis = {s->ax / 8192.0f, s->ay / 8192.0f, s->az / 8192.0f}};
    FusionVector gyro = {.axis = {s->gx / 32.8f, s->gy / 32.8f, s->gz / 32.8f}};
    const float g2 = FusionVectorNormSquared(acc);
    if (g2 < 0.8f * 0.8f || g2 > 1.2f * 1.2f) acc = FUSION_VECTOR_ZERO;
    if (!motion.pose.ready) {
        calibrate(acc, gyro, dt);
        *pose = motion.pose;
        return 0;
    }

    gyro = FusionBiasUpdate(&motion.bias, gyro);
    const int triggered = flick(gyro, dt);
    /* Clip saturated samples just inside Fusion's 98% recovery threshold
     * so that a hard flick cannot re-enable the heading reset at startup. */
    for (unsigned i = 0; i < 3; ++i) {
        if (gyro.array[i] > 979.0f) gyro.array[i] = 979.0f;
        if (gyro.array[i] < -979.0f) gyro.array[i] = -979.0f;
    }
    FusionAhrsSetSamplePeriod(&motion.ahrs, dt);
    FusionAhrsUpdateNoMagnetometer(&motion.ahrs, gyro, acc);

    /* Project the local +Z axis into the neutral device frame. This avoids
     * Euler wraparound, and twist about the screen normal has no parallax. */
    FusionQuaternion relative = FusionQuaternionProduct(motion.inverseCentre,
                                    FusionAhrsGetQuaternion(&motion.ahrs));
    const FusionMatrix rotation = FusionQuaternionToMatrix(relative);
    const float k = dt / (0.050f + dt);
    motion.pose.x += k * (parallax(rotation.element.xz) - motion.pose.x);
    motion.pose.y += k * (parallax(rotation.element.yz) - motion.pose.y);
    *pose = motion.pose;
    return triggered;
}
