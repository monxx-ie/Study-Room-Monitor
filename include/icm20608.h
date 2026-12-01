#ifndef ICM20608_H
#define ICM20608_H

#include <stdint.h>

/* ICM20608 6-axis motion sensor (accelerometer + gyroscope), software I2C
 * bus A: SCL = PF1, SDA = PF0, address 0x68 (shares the bus with the AP3216C).
 *
 * Call from a FreeRTOS task. Return value: 0 = ok, negative = error:
 *   -1 no ACK for address, -2 no ACK for a register byte,
 *   -3 unexpected WHO_AM_I value (see icm20608_last_id()). */

int icm20608_init(void);

/* acc_mg:    acceleration per axis in milli-g (1000 = 1 g), range +/-4 g
 * gyro_dps10: rotation per axis in tenths of a degree per second, range +/-2000 dps */
int icm20608_read(int16_t acc_mg[3], int16_t gyro_dps10[3]);

/* WHO_AM_I value read during init (0xAF expected for ICM-20608-G) */
uint8_t icm20608_last_id(void);

#endif
