#ifndef AHT10_H
#define AHT10_H

#include <stdint.h>

/* AHT10 temperature/humidity sensor, software (bit-banged) I2C.
 * Pins (from the RT-Spark BSP README, to be confirmed on our board):
 *   SCL = PE0, SDA = PE1, I2C address 0x38.
 *
 * Call from a FreeRTOS task (uses vTaskDelay for the sensor's wait times).
 * Values are fixed-point, so printf does not need float support:
 *   temp_c_x100 = 2743  means 27.43 C
 *   rh_x100     = 6120  means 61.20 %RH
 * Return value: 0 = ok, negative = error (see aht10.c). */

int aht10_init(void);
int aht10_read(int32_t *temp_c_x100, int32_t *rh_x100);

#endif
