#ifndef AP3216C_H
#define AP3216C_H

#include <stdint.h>

/* AP3216C ambient light + proximity + IR sensor, software I2C bus A:
 * SCL = PF1, SDA = PF0 (from the RT-Spark README, to be confirmed), address 0x1E.
 *
 * Call from a FreeRTOS task. Return value: 0 = ok, negative = error:
 *   -1 no ACK for address, -2 no ACK for a register byte,
 *   -3 reading invalid (proximity/IR overflow). */

int ap3216c_init(void);

/* als_lux_x100: ambient light in lux * 100 (range 0..20661 lux)
 * ps:           proximity, 0..1023, larger = closer
 * ir:           raw IR level, 0..1023 */
int ap3216c_read(uint32_t *als_lux_x100, uint16_t *ps, uint16_t *ir);

#endif
