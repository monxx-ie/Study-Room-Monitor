#include "icm20608.h"
#include "i2c_soft.h"
#include "FreeRTOS.h"
#include "task.h"

/* I2C bus A: SCL = PF1, SDA = PF0 (same bus as the AP3216C) */
static const i2c_bus_t bus = { GPIOF, GPIO_PIN_1, GPIO_PIN_0 };

#define ICM_ADDR          0x68
#define REG_SMPLRT_DIV    0x19
#define REG_CONFIG        0x1A
#define REG_GYRO_CONFIG   0x1B
#define REG_ACCEL_CONFIG  0x1C
#define REG_ACCEL_CONFIG2 0x1D
#define REG_ACCEL_XOUT_H  0x3B
#define REG_PWR_MGMT_1    0x6B
#define REG_PWR_MGMT_2    0x6C
#define REG_WHO_AM_I      0x75

#define ICM_ERR_ID        (-3)

static uint8_t last_id;

uint8_t icm20608_last_id(void) { return last_id; }

static int wr(uint8_t reg, uint8_t v)
{
    return i2c_soft_mem_write(&bus, ICM_ADDR, reg, &v, 1);
}

int icm20608_init(void)
{
    i2c_soft_init(&bus);
    vTaskDelay(pdMS_TO_TICKS(20));

    int rc = wr(REG_PWR_MGMT_1, 0x80);            /* device reset */
    if (rc != 0) {
        return rc;
    }
    vTaskDelay(pdMS_TO_TICKS(100));
    wr(REG_PWR_MGMT_1, 0x01);                     /* wake up, clock = PLL */
    vTaskDelay(pdMS_TO_TICKS(50));

    rc = i2c_soft_mem_read(&bus, ICM_ADDR, REG_WHO_AM_I, &last_id, 1);
    if (rc != 0) {
        return rc;
    }
    if (last_id != 0xAF && last_id != 0xAE) {     /* ICM-20608-G / -D */
        return ICM_ERR_ID;
    }

    wr(REG_PWR_MGMT_2,    0x00);                  /* all axes on */
    wr(REG_SMPLRT_DIV,    0x07);
    wr(REG_CONFIG,        0x03);                  /* gyro low-pass filter */
    wr(REG_GYRO_CONFIG,   0x18);                  /* +/-2000 dps */
    wr(REG_ACCEL_CONFIG,  0x08);                  /* +/-4 g */
    wr(REG_ACCEL_CONFIG2, 0x03);                  /* accel low-pass filter */
    vTaskDelay(pdMS_TO_TICKS(20));
    return 0;
}

int icm20608_read(int16_t acc_mg[3], int16_t gyro_dps10[3])
{
    uint8_t d[14];
    int rc = i2c_soft_mem_read(&bus, ICM_ADDR, REG_ACCEL_XOUT_H, d, 14);
    if (rc != 0) {
        return rc;
    }

    /* layout: ax ay az temp gx gy gz, each 16-bit big-endian */
    for (int i = 0; i < 3; i++) {
        int16_t a = (int16_t)(((uint16_t)d[2 * i] << 8) | d[2 * i + 1]);
        int16_t g = (int16_t)(((uint16_t)d[8 + 2 * i] << 8) | d[8 + 2 * i + 1]);
        acc_mg[i]     = (int16_t)(((int32_t)a * 1000) / 8192);   /* 8192 LSB/g at +/-4 g */
        gyro_dps10[i] = (int16_t)(((int32_t)g * 100) / 164);     /* 16.4 LSB/dps at +/-2000 dps */
    }
    return 0;
}
