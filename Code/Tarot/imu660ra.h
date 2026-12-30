#ifndef TAROT_IMU660RA_H
#define TAROT_IMU660RA_H

#include <stdint.h>

/* IMU660RA / BMI270, sensor axes, 100 Hz. ±4 g (8192 LSB/g),
 * ±1000 degrees/second (32.8 LSB per degree/second). */
typedef struct {
    int16_t ax, ay, az, gx, gy, gz;
} ImuSample;

enum {
    IMU_OK = 0, IMU_WAIT = 1,
    IMU_CLOCK = -1, IMU_BUS = -2, IMU_NACK = -3, IMU_ID = -4,
    IMU_CONFIG = -5, IMU_VERIFY = -6, IMU_STATE = -7, IMU_STALE = -8
};

/* First 12 words can be inspected directly via SWD. Pin numbers are on GPIOA.
 * probe[] indexes: PA9 SCL at 0x68/69, then PA8 SCL at 0x68/69.
 * A positive probe value is a CHIP_ID. Negative values are transfer errors. */
typedef struct {
    uint32_t scl, sda, address, chip_id, internal_status;
    int32_t error;
    uint32_t stage, status, samples, failures, last_reg, config_sent;
    int32_t probe[4];
    ImuSample last;
} ImuDiag;

extern volatile ImuDiag g_imu_diag;

/* Call from the main thread, after clocks and HAL initialization. */
int Imu_Init(void);
/* 0: new coherent sample, 1: still waiting, <0: error. Only success writes *s. */
int Imu_Read(ImuSample *s);

#endif
