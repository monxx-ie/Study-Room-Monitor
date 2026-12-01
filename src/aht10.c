#include "aht10.h"
#include "i2c_soft.h"
#include "FreeRTOS.h"
#include "task.h"

/* AHT10 on I2C bus B: SCL = PE0, SDA = PE1 (from the RT-Spark README) */
static const i2c_bus_t bus = { GPIOE, GPIO_PIN_0, GPIO_PIN_1 };

#define AHT10_ADDR  0x38

/* error codes returned by aht10_init / aht10_read */
#define AHT10_ERR_NO_ACK_ADDR_W  (-1)
#define AHT10_ERR_NO_ACK_CMD     (-2)
#define AHT10_ERR_NO_ACK_ADDR_R  (-3)
#define AHT10_ERR_BUSY           (-4)

int aht10_init(void)
{
    i2c_soft_init(&bus);
    vTaskDelay(pdMS_TO_TICKS(50));    /* sensor power-up time */

    /* Initialization / calibration command.
     * AHT10 uses 0xE1; AHT20 (and some clones sold as AHT10) use 0xBE.
     * Try 0xE1 first, then 0xBE. Both are followed by 0x08 0x00. */
    static const uint8_t init_cmds[2] = { 0xE1, 0xBE };
    for (int k = 0; k < 2; k++) {
        uint8_t c[3] = { init_cmds[k], 0x08, 0x00 };
        int rc = i2c_soft_write(&bus, AHT10_ADDR, c, 3);
        if (rc == 0) {
            vTaskDelay(pdMS_TO_TICKS(20));
            return 0;
        }
        if (rc == I2C_SOFT_ERR_ADDR) {
            return AHT10_ERR_NO_ACK_ADDR_W;   /* sensor not on the bus at all */
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    return AHT10_ERR_NO_ACK_CMD;
}

int aht10_read(int32_t *temp_c_x100, int32_t *rh_x100)
{
    uint8_t d[6];

    /* trigger measurement: 0xAC 0x33 0x00 */
    const uint8_t trig[3] = { 0xAC, 0x33, 0x00 };
    int rc = i2c_soft_write(&bus, AHT10_ADDR, trig, 3);
    if (rc == I2C_SOFT_ERR_ADDR) { return AHT10_ERR_NO_ACK_ADDR_W; }
    if (rc != 0)                 { return AHT10_ERR_NO_ACK_CMD; }

    vTaskDelay(pdMS_TO_TICKS(90));    /* conversion takes about 75 ms */

    if (i2c_soft_read(&bus, AHT10_ADDR, d, 6) != 0) {
        return AHT10_ERR_NO_ACK_ADDR_R;
    }
    if (d[0] & 0x80) {
        return AHT10_ERR_BUSY;        /* still measuring */
    }

    uint32_t raw_h = ((uint32_t)d[1] << 12) | ((uint32_t)d[2] << 4) | (d[3] >> 4);
    uint32_t raw_t = ((uint32_t)(d[3] & 0x0F) << 16) | ((uint32_t)d[4] << 8) | d[5];

    *rh_x100     = (int32_t)(((uint64_t)raw_h * 10000U) >> 20);
    *temp_c_x100 = (int32_t)((((uint64_t)raw_t * 20000U) >> 20) - 5000);
    return 0;
}
