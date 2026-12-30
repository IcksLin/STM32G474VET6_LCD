/* IMU660RA in I2C mode, CSB high. Bosch BMI270 datasheet BST-BMI270-DS000-08,
 * sections 4.4 and 6. Keep the display's SPI bus and DMA interrupts independent. */
#include "imu660ra.h"
#include "stm32g4xx_hal.h"

static const uint8_t config[] = {
#include "bmi270_config.inc"
};
_Static_assert(sizeof config == 8192, "Expected Bosch BMI270 standard configuration");

enum {
    CHIP_ID = 0x00, STATUS = 0x03, DATA = 0x0c, INTERNAL_STATUS = 0x21,
    ACC_CONF = 0x40, ACC_RANGE = 0x41, GYR_CONF = 0x42, GYR_RANGE = 0x43,
    INIT_CTRL = 0x59, INIT_DATA = 0x5e, PWR_CONF = 0x7c, PWR_CTRL = 0x7d, CMD = 0x7e,
    BMI270_ID = 0x24, READY = 6, HALF_US = 3
};

volatile ImuDiag g_imu_diag;
static uint32_t scl, sda, ticks_us, last_ms;
static uint8_t addr;

/* Unsigned deltas tolerate CYCCNT wrap. Do not zero an application timebase. */
static void wait_us(uint32_t us)
{
    uint32_t t = DWT->CYCCNT, ticks = us * ticks_us;
    while ((uint32_t)(DWT->CYCCNT - t) < ticks) {}
}

static inline void release(uint32_t pin) { GPIOA->BSRR = pin; }
static inline void low(uint32_t pin) { GPIOA->BSRR = pin << 16; }

static int clock_high(void)
{
    release(scl);
    uint32_t t = DWT->CYCCNT;
    while (!(GPIOA->IDR & scl)) {
        if ((uint32_t)(DWT->CYCCNT - t) >= 100u * ticks_us) return IMU_BUS;
    }
    return IMU_OK;
}

/* Also used for repeated START, with SCL initially held low. */
static int start(void)
{
    release(sda);
    wait_us(HALF_US);
    if (clock_high()) return IMU_BUS;
    wait_us(HALF_US);
    if (!(GPIOA->IDR & sda)) return IMU_BUS;
    low(sda);
    wait_us(HALF_US);
    low(scl);
    return IMU_OK;
}

static int stop(int rc)
{
    if (rc == IMU_BUS) {
        release(scl | sda);
        return rc;
    }
    low(sda);
    wait_us(HALF_US);
    int fault = clock_high();
    wait_us(HALF_US);
    release(sda);
    wait_us(HALF_US);
    return fault || !(GPIOA->IDR & sda) ? IMU_BUS : rc;
}

/* A transmitted one leaves SDA high-impedance for incoming data and ACK. */
static int bit_io(unsigned one)
{
    if (one) release(sda);
    else low(sda);
    wait_us(HALF_US);
    if (clock_high()) return IMU_BUS;
    wait_us(HALF_US);
    int bit = (GPIOA->IDR & sda) != 0;
    low(scl);
    return bit;
}

static int send_byte(uint8_t value)
{
    for (unsigned mask = 0x80; mask; mask >>= 1) {
        if (bit_io(value & mask) < 0) return IMU_BUS;
    }
    int bit = bit_io(1);
    return bit > 0 ? IMU_NACK : bit;
}

static int select_reg(uint8_t reg)
{
    g_imu_diag.last_reg = reg;
    int rc = start();
    if (!rc) rc = send_byte((uint8_t)(addr << 1));
    if (!rc) rc = send_byte(reg);
    return rc;
}

static int read_regs(uint8_t reg, uint8_t *dst, unsigned len)
{
    int rc = select_reg(reg);
    if (!rc) rc = start();
    if (!rc) rc = send_byte((uint8_t)((addr << 1) | 1u));
    if (rc) return stop(rc);
    for (unsigned n = 0; n < len; ++n) {
        unsigned value = 0;
        for (unsigned k = 0; k < 8; ++k) {
            int bit = bit_io(1);
            if (bit < 0) return stop(bit);
            value = (value << 1) | (unsigned)bit;
        }
        dst[n] = (uint8_t)value;
        if (bit_io(n + 1 == len) < 0) return stop(IMU_BUS);
    }
    return stop(IMU_OK);
}

static int write_reg(uint8_t reg, uint8_t value)
{
    int rc = select_reg(reg);
    if (!rc) rc = send_byte(value);
    rc = stop(rc);
    wait_us(500); /* Covers suspended mode's 450 us inter-write interval. */
    return rc;
}

static int verify_setting(uint8_t reg, uint8_t value)
{
    uint8_t check;
    int rc = write_reg(reg, value);
    if (!rc) rc = read_regs(reg, &check, 1);
    if (rc) return rc;
    return check == value ? IMU_OK : IMU_VERIFY;
}

static int probe(void)
{
    /* Never program an address on an ACK alone. Only the CHIP_ID register
     * pointer is sent during discovery; the first register write is reset. */
    int result = IMU_NACK;
    for (unsigned i = 0; i < 4; ++i) {
        scl = i < 2 ? GPIO_PIN_9 : GPIO_PIN_8;
        sda = i < 2 ? GPIO_PIN_8 : GPIO_PIN_9;
        addr = (uint8_t)(0x68 + (i & 1));
        wait_us(500);
        uint8_t id;
        int rc = read_regs(CHIP_ID, &id, 1);
        if (rc) {
            g_imu_diag.probe[i] = rc;
            if (rc == IMU_BUS && result == IMU_NACK) result = rc;
            continue;
        }
        g_imu_diag.probe[i] = id;
        g_imu_diag.scl = i < 2 ? 9 : 8;
        g_imu_diag.sda = i < 2 ? 8 : 9;
        g_imu_diag.address = addr;
        g_imu_diag.chip_id = id;
        if (id == BMI270_ID) return IMU_OK;
        result = IMU_ID;
    }
    return result;
}

static int init_sensor(void)
{
    g_imu_diag.stage = 1;
    int rc = probe();
    if (rc) return rc;

    /* A Cortex-M reset may leave a running BMI270. INIT_CTRL=1 is allowed
     * only once per sensor reset. */
    g_imu_diag.stage = 2;
    wait_us(500);
    rc = write_reg(CMD, 0xb6);
    if (rc) return rc;
    wait_us(3000);
    uint8_t value;
    rc = read_regs(CHIP_ID, &value, 1);
    if (rc) return rc;
    if (value != BMI270_ID) return IMU_ID;
    wait_us(500);
    rc = write_reg(PWR_CONF, 0x02); /* Disable advanced power save. */
    if (!rc) rc = write_reg(INIT_CTRL, 0);
    if (rc) return rc;

    /* One continuous 8192-byte burst starts at the reset word address 0.
     * This avoids any extra RAM for the image or manual INIT_ADDR updates. */
    g_imu_diag.stage = 3;
    rc = select_reg(INIT_DATA);
    for (unsigned i = 0; !rc && i < sizeof config; ++i) {
        rc = send_byte(config[i]);
        if (!rc) g_imu_diag.config_sent = i + 1;
    }
    rc = stop(rc);
    if (rc) return rc;
    wait_us(500);
    rc = write_reg(INIT_CTRL, 1);
    if (rc) return rc;

    g_imu_diag.stage = 4;
    for (unsigned i = 0; i < 30; ++i) {
        wait_us(1000);
        rc = read_regs(INTERNAL_STATUS, &value, 1);
        if (rc) return rc;
        g_imu_diag.internal_status = value;
        if ((value & 0x0f) == 1) break;
    }
    if ((value & 0x0f) != 1) return IMU_CONFIG;

    g_imu_diag.stage = 5;
    rc = verify_setting(PWR_CTRL, 0x0e); /* Accelerometer, gyro and temperature. */
    if (!rc) rc = verify_setting(ACC_CONF, 0xa8); /* 100 Hz, normal bandwidth. */
    if (!rc) rc = verify_setting(ACC_RANGE, 0x01);
    if (!rc) rc = verify_setting(GYR_CONF, 0xa8);
    if (!rc) rc = verify_setting(GYR_RANGE, 0x01);
    if (rc) return rc;
    g_imu_diag.stage = READY;
    last_ms = HAL_GetTick();
    return IMU_OK;
}

int Imu_Init(void)
{
    g_imu_diag = (ImuDiag){0};
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    ticks_us = SystemCoreClock / 1000000u;
    uint32_t before = DWT->CYCCNT;
    for (unsigned i = 0; i < 32; ++i) __NOP();
    if (!ticks_us || before == DWT->CYCCNT) return g_imu_diag.error = IMU_CLOCK;

    __HAL_RCC_GPIOA_CLK_ENABLE();
    GPIO_InitTypeDef pins = {0};
    pins.Pin = GPIO_PIN_8 | GPIO_PIN_9;
    pins.Mode = GPIO_MODE_OUTPUT_OD;
    pins.Pull = GPIO_PULLUP;
    pins.Speed = GPIO_SPEED_FREQ_HIGH;
    release(pins.Pin);
    HAL_GPIO_Init(GPIOA, &pins);
    wait_us(2000);
    int rc = init_sensor();
    g_imu_diag.error = rc;
    return rc;
}

static int16_t sample16(const uint8_t *p)
{
    return (int16_t)(p[0] | ((uint16_t)p[1] << 8));
}

int Imu_Read(ImuSample *s)
{
    if (!s || g_imu_diag.stage != READY) return IMU_STATE;
    uint8_t status, buf[12];
    int rc = read_regs(STATUS, &status, 1);
    if (!rc) {
        g_imu_diag.status = status;
        if ((status & 0xc0) != 0xc0) {
            if ((uint32_t)(HAL_GetTick() - last_ms) < 300u) return IMU_WAIT;
            rc = IMU_STALE;
        } else {
            /* DATA_8...DATA_19 are shadowed together for the burst. */
            rc = read_regs(DATA, buf, sizeof buf);
        }
    }
    g_imu_diag.error = rc;
    if (rc) {
        ++g_imu_diag.failures;
        return rc;
    }
    last_ms = HAL_GetTick();
    *s = (ImuSample){sample16(buf), sample16(buf + 2), sample16(buf + 4),
                     sample16(buf + 6), sample16(buf + 8), sample16(buf + 10)};
    g_imu_diag.last = *s;
    ++g_imu_diag.samples;
    return IMU_OK;
}
