#include "ap3216c.h"
#include "i2c_soft.h"
#include "FreeRTOS.h"
#include "task.h"

/* I2C bus A: SCL = PF1, SDA = PF0 */
static const i2c_bus_t bus = { GPIOF, GPIO_PIN_1, GPIO_PIN_0 };

#define AP_ADDR        0x1E
#define REG_SYS_CONFIG 0x00
#define REG_DATA_START 0x0A    /* IR low, IR high, ALS low, ALS high, PS low, PS high */

#define AP_ERR_INVALID (-3)

int ap3216c_init(void)
{
    i2c_soft_init(&bus);
    vTaskDelay(pdMS_TO_TICKS(20));

    uint8_t v = 0x04;                          /* software reset */
    int rc = i2c_soft_mem_write(&bus, AP_ADDR, REG_SYS_CONFIG, &v, 1);
    if (rc != 0) {
        return rc;
    }
    vTaskDelay(pdMS_TO_TICKS(100));

    v = 0x03;                                  /* ALS + PS + IR all active */
    rc = i2c_soft_mem_write(&bus, AP_ADDR, REG_SYS_CONFIG, &v, 1);
    vTaskDelay(pdMS_TO_TICKS(150));            /* first conversion */
    return rc;
}

int ap3216c_read(uint32_t *als_lux_x100, uint16_t *ps, uint16_t *ir)
{
    /* Read the six data registers ONE AT A TIME, low byte before high byte.
     * A single 6-byte burst read returned repeating IR data in place of ALS
     * and proximity on this sensor. Finding taken from the public repo
     * msyennna/rt-spark-edge-ai-consumer-product (src/sensor_probe.cpp); the
     * code here is our own. */
    uint8_t d[6];
    for (uint8_t i = 0; i < 6; i++) {
        int rc = i2c_soft_mem_read(&bus, AP_ADDR, (uint8_t)(REG_DATA_START + i), &d[i], 1);
        if (rc != 0) {
            return rc;
        }
    }

    /* IR: low byte bit7 = overflow (invalid) */
    if (d[0] & 0x80) {
        return AP_ERR_INVALID;
    }
    *ir = (uint16_t)(((uint16_t)d[1] << 2) | (d[0] & 0x03));

    /* ALS: 16-bit count, 0.36 lux per count in the default range */
    uint32_t als = ((uint32_t)d[3] << 8) | d[2];
    *als_lux_x100 = als * 36U;

    /* PS: low byte bit6 or high byte bit6 = IR overflow (invalid) */
    if ((d[4] & 0x40) || (d[5] & 0x40)) {
        return AP_ERR_INVALID;
    }
    *ps = (uint16_t)(((uint16_t)(d[5] & 0x3F) << 4) | (d[4] & 0x0F));
    return 0;
}
