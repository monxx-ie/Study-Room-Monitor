#include "es8388.h"
#include "i2c_soft.h"
#include "log.h"
#include "FreeRTOS.h"
#include "task.h"

/* Register values follow the ES8388 datasheet (Rev 5.0, section 6) and the
 * ADC part of the public ESPHome es8388 driver's start-up sequence
 * (esphome/components/es8388, MIT licence). Only recording is set up; the DAC
 * stays off. */

static const i2c_bus_t bus = { GPIOF, GPIO_PIN_1, GPIO_PIN_0 };
#define CODEC_ADDR 0x10

#define R_CONTROL1     0x00
#define R_CONTROL2     0x01
#define R_CHIPPOWER    0x02
#define R_ADCPOWER     0x03
#define R_MASTERMODE   0x08
#define R_ADCCONTROL1  0x09   /* mic PGA gain */
#define R_ADCCONTROL2  0x0A   /* input select */
#define R_ADCCONTROL3  0x0B
#define R_ADCCONTROL4  0x0C   /* word length + format */
#define R_ADCCONTROL5  0x0D   /* MCLK / sample rate ratio */
#define R_ADCCONTROL6  0x0E   /* high-pass filter */
#define R_ADCCONTROL7  0x0F   /* mute / ramp */
#define R_ADCCONTROL8  0x10   /* left digital volume */
#define R_ADCCONTROL9  0x11   /* right digital volume */
#define R_ADCCONTROL10 0x12   /* ALC */
#define R_DACCONTROL21 0x2B   /* shared LRCK */

static int wr(uint8_t reg, uint8_t val)
{
    return i2c_soft_mem_write(&bus, CODEC_ADDR, reg, &val, 1);
}

static int rd(uint8_t reg, uint8_t *val)
{
    return i2c_soft_mem_read(&bus, CODEC_ADDR, reg, val, 1);
}

#define W(reg, val) do { int e_ = wr((reg), (val)); if (e_ != 0) { return e_; } } while (0)

int es8388_init_record(void)
{
    i2c_soft_init(&bus);

    W(R_MASTERMODE, 0x00);        /* I2S slave: the STM32 supplies BCLK and LRCK */
    W(R_CONTROL2, 0x50);          /* analog and bias power on */
    W(R_CHIPPOWER, 0x00);         /* all blocks on */
    W(R_CONTROL1, 0x12);          /* reference on, 500k VMID, same LRCK */
    W(R_DACCONTROL21, 0x80);      /* ADC and DAC share LRCK (slave mode) */
    W(R_ADCPOWER, 0xFF);          /* ADC powered down while it is configured */
    W(R_ADCCONTROL1, 0x88);       /* mic PGA +24 dB (maximum), both channels */
    W(R_ADCCONTROL2, 0xF0);       /* LIN1-RIN1 differential input (the onboard mic) */
    W(R_ADCCONTROL3, 0x02);       /* stereo, differential pair 1 */
    W(R_ADCCONTROL4, 0x0C);       /* 16-bit, I2S (Philips) format */
    W(R_ADCCONTROL5, 0x02);       /* single speed, MCLK = 256 x Fs */
    W(R_ADCCONTROL6, 0x30);       /* high-pass filter on (removes DC offset) */
    W(R_ADCCONTROL8, 0x00);       /* digital volume 0 dB */
    W(R_ADCCONTROL9, 0x00);
    W(R_ADCCONTROL10, 0x38);      /* ALC off: we want the raw level */
    W(R_DACCONTROL21, 0x80);
    W(R_CHIPPOWER, 0xF0);         /* hold the internal state machine in reset ... */
    vTaskDelay(pdMS_TO_TICKS(2));
    W(R_CHIPPOWER, 0x00);         /* ... then release it */
    W(R_ADCCONTROL7, 0x60);       /* ADC unmuted, with fade-in */
    W(R_ADCPOWER, 0x09);          /* ADC and line inputs on; mic bias off (the board
                                   * biases the microphone through resistors) */

    /* read back a few registers: this proves the codec answers and kept the values */
    uint8_t v4 = 0, v5 = 0, v2 = 0, pw = 0;
    int rc = rd(R_ADCCONTROL4, &v4);
    if (rc == 0) {
        rc = rd(R_ADCCONTROL5, &v5);
    }
    if (rc == 0) {
        rc = rd(R_ADCCONTROL2, &v2);
    }
    if (rc == 0) {
        rc = rd(R_ADCPOWER, &pw);
    }
    if (rc != 0) {
        log_printf("ES8388 read-back failed (%d)\r\n", rc);
        return rc;
    }
    log_printf("ES8388 regs: fmt %02X ratio %02X input %02X adcpower %02X\r\n", v4, v5, v2, pw);
    if (v4 != 0x0C || v5 != 0x02 || v2 != 0xF0 || pw != 0x09) {
        return -10;
    }
    return 0;
}
