#ifndef LCD_H
#define LCD_H

/* Onboard 240x240 ST7789 LCD on the FSMC bus (bank 3, 8-bit, 8080-style).
 * Pins (proven on our RT-Spark board):
 *   data D0..D7 = PD14 PD15 PD0 PD1 PE7 PE8 PE9 PE10
 *   NOE = PD4, NWE = PD5, chip select NE3 = PG10, RS (command/data) = A18 = PD13
 *   reset = PD3 (active low), backlight = PF9 (high = on)
 * Command register at 0x68000000, data register at 0x68040000.
 *
 * lcd_start() creates the display task. It shows the readings from
 * status.h and the alert state from alert.h, refreshed twice a second. */

void lcd_start(void);

#endif
