#ifndef I2C_SOFT_H
#define I2C_SOFT_H

#include <stdint.h>
#include "stm32f4xx_hal.h"

/* Software (bit-banged) I2C master, about 100 kHz. One bus = one SCL pin
 * and one SDA pin on the same GPIO port. Open-drain outputs with pull-ups.
 * Call from a task. Addresses are 7-bit. A bus must be used by one task
 * at a time. */

typedef struct {
    GPIO_TypeDef *port;
    uint16_t      scl;   /* GPIO_PIN_x */
    uint16_t      sda;   /* GPIO_PIN_x */
} i2c_bus_t;

#define I2C_SOFT_ERR_ADDR  (-1)   /* no ACK for the device address */
#define I2C_SOFT_ERR_DATA  (-2)   /* no ACK for a data/register byte */

void i2c_soft_init(const i2c_bus_t *bus);

int i2c_soft_write(const i2c_bus_t *bus, uint8_t addr7,
                   const uint8_t *data, int len);
int i2c_soft_read(const i2c_bus_t *bus, uint8_t addr7,
                  uint8_t *buf, int len);

/* register access: [START addr+W reg] [RESTART addr+R data...] STOP */
int i2c_soft_mem_read(const i2c_bus_t *bus, uint8_t addr7, uint8_t reg,
                      uint8_t *buf, int len);
int i2c_soft_mem_write(const i2c_bus_t *bus, uint8_t addr7, uint8_t reg,
                       const uint8_t *data, int len);

#endif
