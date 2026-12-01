#ifndef ES8388_H
#define ES8388_H

#include <stdint.h>

/* ES8388 audio codec, used only to record from the onboard microphone M1.
 * Control: software I2C bus A (SCL PF1, SDA PF0), 7-bit address 0x10
 * (CE/CSB low on the Spark-1 board). Audio data: I2S3, the codec is the slave.
 * The I2S master clock (MCLK) must already be running when this is called.
 *
 * Microphone path on the board (Spark-1 schematic V1.0): M1 -> MIC_P / MIC_N ->
 * LINPUT1 / RINPUT1, used as a differential input.
 *
 * Call from the task that owns I2C bus A (the sensor task). Returns 0 or a
 * negative I2C error (-1 no ACK for address, -2 no ACK for a register). A
 * read-back mismatch returns -10. */
int es8388_init_record(void);

#endif
