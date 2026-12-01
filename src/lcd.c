#include "lcd.h"
#include "status.h"
#include "alert.h"
#include "audio.h"
#include "monitor.h"
#include "net.h"
#include "log.h"
#include "watchdog.h"
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define LCD_CMD_ADDR   0x68000000UL
#define LCD_DATA_ADDR  0x68040000UL     /* A18 high = data */
#define LCD_W 240
#define LCD_HGT 240

/* RGB565 colors */
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))
#define COL_BG    RGB565(10, 14, 30)       /* page */
#define COL_HDR   RGB565(24, 64, 128)      /* title bar */
#define COL_CARD  RGB565(30, 38, 62)       /* value cards and chips */
#define COL_TXT   RGB565(255, 255, 255)
#define COL_TITLE RGB565(255, 255, 255)
#define COL_DIM   RGB565(150, 160, 185)
#define COL_ERR   RGB565(255, 90, 80)      /* value out of range */
#define COL_GOOD  RGB565(90, 225, 125)     /* value fine */
#define COL_YEL   RGB565(255, 200, 40)     /* value close to a limit, motion */
#define COL_OKBAR RGB565(20, 105, 60)      /* banner: all fine */
#define COL_ALRM1 RGB565(215, 30, 30)      /* banner: alert, blink phase 1 */
#define COL_ALRM2 RGB565(120, 12, 12)      /* banner: alert, blink phase 2 */
#define COL_DARK  RGB565(20, 20, 30)       /* dark text on a bright chip */

#define STALE_AFTER_MS  6000     /* sensor task updates every 2 s */

#ifdef LCD_HOST_TEST            /* PC preview (tools/lcd_preview): draw into a picture instead */
void host_lcd_cmd(uint8_t c);
void host_lcd_data(uint8_t d);
static inline void lcd_cmd(uint8_t c)  { host_lcd_cmd(c); }
static inline void lcd_data(uint8_t d) { host_lcd_data(d); }
static inline uint8_t lcd_read(void)   { return 0; }
#else
static inline void lcd_cmd(uint8_t c)  { *(volatile uint8_t *)LCD_CMD_ADDR = c; }
static inline void lcd_data(uint8_t d) { *(volatile uint8_t *)LCD_DATA_ADDR = d; }
static inline uint8_t lcd_read(void)   { return *(volatile uint8_t *)LCD_DATA_ADDR; }
#endif

static void lcd_hw_init(void)
{
    __HAL_RCC_GPIOD_CLK_ENABLE();
    __HAL_RCC_GPIOE_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();
    __HAL_RCC_GPIOG_CLK_ENABLE();
    __HAL_RCC_FSMC_CLK_ENABLE();

    GPIO_InitTypeDef g = {0};
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_NOPULL;
    g.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF12_FSMC;

    /* PD0 D2, PD1 D3, PD4 NOE, PD5 NWE, PD13 A18 (RS), PD14 D0, PD15 D1 */
    g.Pin = GPIO_PIN_0 | GPIO_PIN_1 | GPIO_PIN_4 | GPIO_PIN_5 |
            GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOD, &g);
    /* PE7..PE10 = D4..D7 */
    g.Pin = GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10;
    HAL_GPIO_Init(GPIOE, &g);
    /* PG10 = NE3 chip select */
    g.Pin = GPIO_PIN_10;
    HAL_GPIO_Init(GPIOG, &g);

    /* reset (PD3) and backlight (PF9) are plain outputs */
    g.Mode      = GPIO_MODE_OUTPUT_PP;
    g.Alternate = 0;
    g.Speed     = GPIO_SPEED_FREQ_LOW;
    g.Pin = GPIO_PIN_3;
    HAL_GPIO_Init(GPIOD, &g);
    g.Pin = GPIO_PIN_9;
    HAL_GPIO_Init(GPIOF, &g);
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_9, GPIO_PIN_RESET);   /* backlight off */
    HAL_GPIO_WritePin(GPIOD, GPIO_PIN_3, GPIO_PIN_SET);     /* reset released */

    /* FSMC bank 3: 8-bit SRAM-style, separate read and write timing.
     * Timing values are the ones that worked on our board. */
    FSMC_Bank1->BTCR[5]  = 0x0FUL | (60UL << 8);                      /* read: ADDSET 15, DATAST 60 */
    FSMC_Bank1E->BWTR[4] = 0x09UL | (8UL << 8);                       /* write: ADDSET 9, DATAST 8 */
    FSMC_Bank1->BTCR[4]  = (1UL << 0) | (1UL << 12) | (1UL << 14);    /* MBKEN, WREN, EXTMOD */
}

/* ST7789 initialization: command, number of parameters, parameters */
typedef struct { uint8_t cmd; uint8_t n; uint8_t d[14]; } lcd_step_t;

static const lcd_step_t init_steps[] = {
    { 0x36, 1,  { 0x00 } },                                  /* memory access control */
    { 0x3A, 1,  { 0x65 } },                                  /* 16-bit pixels (RGB565) */
    { 0xB2, 5,  { 0x0C, 0x0C, 0x00, 0x33, 0x33 } },
    { 0xB7, 1,  { 0x35 } },
    { 0xBB, 1,  { 0x37 } },
    { 0xC0, 1,  { 0x2C } },
    { 0xC2, 1,  { 0x01 } },
    { 0xC3, 1,  { 0x12 } },
    { 0xC4, 1,  { 0x20 } },
    { 0xC6, 1,  { 0x0F } },
    { 0xD0, 2,  { 0xA4, 0xA1 } },
    { 0xE0, 14, { 0xD0, 0x04, 0x0D, 0x11, 0x13, 0x2B, 0x3F, 0x54, 0x4C, 0x18, 0x0D, 0x0B, 0x1F, 0x23 } },
    { 0xE1, 14, { 0xD0, 0x04, 0x0C, 0x11, 0x13, 0x2C, 0x3F, 0x44, 0x51, 0x2F, 0x1F, 0x1F, 0x20, 0x23 } },
    { 0x21, 0,  { 0 } },                                     /* display inversion on */
    { 0x35, 1,  { 0x00 } },                                  /* tearing effect line on */
};

static void lcd_init(void)
{
    lcd_hw_init();

    /* hardware reset pulse */
    HAL_GPIO_WritePin(GPIOD, GPIO_PIN_3, GPIO_PIN_RESET);
    vTaskDelay(pdMS_TO_TICKS(100));
    HAL_GPIO_WritePin(GPIOD, GPIO_PIN_3, GPIO_PIN_SET);
    vTaskDelay(pdMS_TO_TICKS(100));

    /* read the display ID as a wiring check */
    lcd_cmd(0x04);
    (void)lcd_read();                       /* dummy read */
    uint8_t id0 = lcd_read();
    uint8_t id1 = lcd_read();
    uint8_t id2 = lcd_read();
    log_printf("LCD ID: %02X %02X %02X\r\n", id0, id1, id2);

    for (unsigned i = 0; i < sizeof(init_steps) / sizeof(init_steps[0]); i++) {
        lcd_cmd(init_steps[i].cmd);
        for (uint8_t j = 0; j < init_steps[i].n; j++) {
            lcd_data(init_steps[i].d[j]);
        }
    }
    lcd_cmd(0x11);                          /* sleep out */
    vTaskDelay(pdMS_TO_TICKS(120));
    lcd_cmd(0x29);                          /* display on */
}

static void lcd_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    lcd_cmd(0x2A);
    lcd_data((uint8_t)(x0 >> 8)); lcd_data((uint8_t)(x0 & 0xFF));
    lcd_data((uint8_t)(x1 >> 8)); lcd_data((uint8_t)(x1 & 0xFF));
    lcd_cmd(0x2B);
    lcd_data((uint8_t)(y0 >> 8)); lcd_data((uint8_t)(y0 & 0xFF));
    lcd_data((uint8_t)(y1 >> 8)); lcd_data((uint8_t)(y1 & 0xFF));
    lcd_cmd(0x2C);
}

static inline void lcd_pixel(uint16_t c)
{
    lcd_data((uint8_t)(c >> 8));
    lcd_data((uint8_t)(c & 0xFF));
}

static void lcd_fill(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    lcd_window(x, y, (uint16_t)(x + w - 1), (uint16_t)(y + h - 1));
    for (uint32_t i = 0; i < (uint32_t)w * h; i++) {
        lcd_pixel(color);
    }
}

/* Standard 5x7 font, ASCII 0x20..0x5A (upper case only),
 * 5 bytes per character, one byte per column, bit 0 = top row. */
static const uint8_t font5x7[] = {
    0x00,0x00,0x00,0x00,0x00, 0x00,0x00,0x5F,0x00,0x00, 0x00,0x07,0x00,0x07,0x00, 0x14,0x7F,0x14,0x7F,0x14,
    0x24,0x2A,0x7F,0x2A,0x12, 0x23,0x13,0x08,0x64,0x62, 0x36,0x49,0x56,0x20,0x50, 0x00,0x08,0x07,0x03,0x00,
    0x00,0x1C,0x22,0x41,0x00, 0x00,0x41,0x22,0x1C,0x00, 0x2A,0x1C,0x7F,0x1C,0x2A, 0x08,0x08,0x3E,0x08,0x08,
    0x00,0x80,0x70,0x30,0x00, 0x08,0x08,0x08,0x08,0x08, 0x00,0x00,0x60,0x60,0x00, 0x20,0x10,0x08,0x04,0x02,
    0x3E,0x51,0x49,0x45,0x3E, 0x00,0x42,0x7F,0x40,0x00, 0x72,0x49,0x49,0x49,0x46, 0x21,0x41,0x49,0x4D,0x33,
    0x18,0x14,0x12,0x7F,0x10, 0x27,0x45,0x45,0x45,0x39, 0x3C,0x4A,0x49,0x49,0x31, 0x41,0x21,0x11,0x09,0x07,
    0x36,0x49,0x49,0x49,0x36, 0x46,0x49,0x49,0x29,0x1E, 0x00,0x00,0x14,0x00,0x00, 0x00,0x40,0x34,0x00,0x00,
    0x00,0x08,0x14,0x22,0x41, 0x14,0x14,0x14,0x14,0x14, 0x00,0x41,0x22,0x14,0x08, 0x02,0x01,0x59,0x09,0x06,
    0x3E,0x41,0x5D,0x59,0x4E, 0x7C,0x12,0x11,0x12,0x7C, 0x7F,0x49,0x49,0x49,0x36, 0x3E,0x41,0x41,0x41,0x22,
    0x7F,0x41,0x41,0x41,0x3E, 0x7F,0x49,0x49,0x49,0x41, 0x7F,0x09,0x09,0x09,0x01, 0x3E,0x41,0x41,0x51,0x73,
    0x7F,0x08,0x08,0x08,0x7F, 0x00,0x41,0x7F,0x41,0x00, 0x20,0x40,0x41,0x3F,0x01, 0x7F,0x08,0x14,0x22,0x41,
    0x7F,0x40,0x40,0x40,0x40, 0x7F,0x02,0x1C,0x02,0x7F, 0x7F,0x04,0x08,0x10,0x7F, 0x3E,0x41,0x41,0x41,0x3E,
    0x7F,0x09,0x09,0x09,0x06, 0x3E,0x41,0x51,0x21,0x5E, 0x7F,0x09,0x19,0x29,0x46, 0x26,0x49,0x49,0x49,0x32,
    0x03,0x01,0x7F,0x01,0x03, 0x3F,0x40,0x40,0x40,0x3F, 0x1F,0x20,0x40,0x20,0x1F, 0x3F,0x40,0x38,0x40,0x3F,
    0x63,0x14,0x08,0x14,0x63, 0x03,0x04,0x78,0x04,0x03, 0x61,0x59,0x49,0x4D,0x43,
};

/* draw one character, scaled s times, on a solid background */
static void lcd_char(uint16_t x, uint16_t y, char ch, int s, uint16_t fg, uint16_t bg)
{
    if (ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - 32);
    }
    if (ch < 0x20 || ch > 0x5A) {
        ch = '?';
    }
    const uint8_t *glyph = &font5x7[(ch - 0x20) * 5];

    lcd_window(x, y, (uint16_t)(x + 6 * s - 1), (uint16_t)(y + 8 * s - 1));
    for (int row = 0; row < 8 * s; row++) {
        int gy = row / s;
        for (int col = 0; col < 6 * s; col++) {
            int gx = col / s;
            int on = (gx < 5 && gy < 7) ? ((glyph[gx] >> gy) & 1) : 0;
            lcd_pixel(on ? fg : bg);
        }
    }
}

static void lcd_text(uint16_t x, uint16_t y, const char *str, int s, uint16_t fg, uint16_t bg)
{
    while (*str) {
        lcd_char(x, y, *str++, s, fg, bg);
        x = (uint16_t)(x + 6 * s);
    }
}

/* ---------- screen layout (240 x 240) ----------
 *   0..25    title bar with the network dot
 *  30..61    banner: ALL OK (green) or the alert text (red, blinking)
 *  68..123   cards TEMP | HUMID
 * 128..183   cards LIGHT | PROX
 * 188..209   chips MOTION | CRY
 * 214..234   age of the data and the button hints
 * Only what changed is redrawn, so the screen does not flicker. */
#define CARD_W 114
#define CARD_H 56
#define CHIP_H 22
static const uint16_t card_x[4] = { 4, 122, 4, 122 };
static const uint16_t card_y[4] = { 68, 68, 128, 128 };
static const char *const card_label[4] = { "TEMPERATURE", "HUMIDITY", "LIGHT", "PROXIMITY" };

/* what is on the screen now, to skip redraws */
static char     shown_val[4][8];
static uint16_t shown_col[4];
static int      shown_banner;                 /* 0 none yet, 1 ok, 2 alert phase 1, 3 alert phase 2 */
static char     shown_reason[24];
static int      shown_net = -1;
static int      shown_motion = -1;
static int      shown_cry = -1;

static void text_centered(uint16_t x, uint16_t w, uint16_t y, const char *str, int sc, uint16_t fg, uint16_t bg)
{
    int tw = (int)strlen(str) * 6 * sc;
    int off = (w > tw) ? (w - tw) / 2 : 0;
    lcd_text((uint16_t)(x + off), y, str, sc, fg, bg);
}

static void screen_static(void)
{
    lcd_fill(0, 0, LCD_W, LCD_HGT, COL_BG);
    lcd_fill(0, 0, LCD_W, 26, COL_HDR);
    lcd_text(8, 5, "STUDY ROOM"   , 2, COL_TITLE, COL_HDR);
    lcd_text(172, 9, "WIFI", 1, COL_TXT, COL_HDR);
    for (int i = 0; i < 4; i++) {
        lcd_fill(card_x[i], card_y[i], CARD_W, CARD_H, COL_CARD);
        lcd_text((uint16_t)(card_x[i] + 10), (uint16_t)(card_y[i] + 6), card_label[i], 1, COL_DIM, COL_CARD);
        shown_val[i][0] = '\0';
        shown_col[i] = 0;
    }
    shown_banner = 0;
    shown_reason[0] = '\0';
    shown_net = shown_motion = shown_cry = -1;
}

static void banner_draw(int kind, const char *reason)
{
    uint16_t bg = (kind == 1) ? COL_OKBAR : (kind == 2) ? COL_ALRM1 : (kind == 4) ? COL_YEL : COL_ALRM2;
    uint16_t fg = (kind == 4) ? COL_DARK : COL_TXT;
    char txt[24];
    if (kind == 1) {
        snprintf(txt, sizeof(txt), "ALL OK");
    } else if (kind == 4) {
        snprintf(txt, sizeof(txt), "NO NETWORK");   /* device fault: readings are not reaching the server */
    } else {
        snprintf(txt, sizeof(txt), "! %.17s", reason);
    }
    lcd_fill(0, 30, LCD_W, 32, bg);
    text_centered(0, LCD_W, 38, txt, 2, fg, bg);
}

static void card_value(int i, const char *val, const char *unit, uint16_t col)
{
    if (col == shown_col[i] && strcmp(val, shown_val[i]) == 0) {
        return;
    }
    snprintf(shown_val[i], sizeof(shown_val[i]), "%s", val);
    shown_col[i] = col;
    uint16_t x = card_x[i], y = card_y[i];
    lcd_fill(x, y, 4, CARD_H, col);                                   /* accent bar */
    lcd_fill((uint16_t)(x + 10), (uint16_t)(y + 18), CARD_W - 14, 34, COL_CARD);
    lcd_text((uint16_t)(x + 10), (uint16_t)(y + 24), val, 3, col, COL_CARD);
    int ux = 10 + (int)strlen(val) * 18 + 4;
    if (unit[0] && ux + (int)strlen(unit) * 12 <= CARD_W - 2) {
        lcd_text((uint16_t)(x + ux), (uint16_t)(y + 32), unit, 2, COL_DIM, COL_CARD);
    }
}

static void chip_draw(uint16_t x, const char *txt, uint16_t bg, uint16_t fg)
{
    lcd_fill(x, 188, CARD_W, CHIP_H, bg);
    text_centered(x, CARD_W, 191, txt, 2, fg, bg);
}

/* colour of a value that has a low and a high limit */
static uint16_t range_col(int32_t v, int32_t lo, int32_t hi, int32_t margin)
{
    if (v > hi || v < lo) {
        return COL_ERR;
    }
    if (v > hi - margin || v < lo + margin) {
        return COL_YEL;
    }
    return COL_GOOD;
}

static void screen_update(const status_t *s, uint32_t now, int alert, const char *reason, int net, int cry)
{
    char b[16];

    /* banner */
    int kind = alert ? (((now / 500U) & 1U) ? 3 : 2) : (net ? 1 : 4);   /* 4: no network is a fault, not "all ok" */
    if (kind != shown_banner || (alert && strcmp(reason, shown_reason) != 0)) {
        banner_draw(kind, reason);
        shown_banner = kind;
        snprintf(shown_reason, sizeof(shown_reason), "%s", reason);
    }

    /* network dot in the title bar */
    if (net != shown_net) {
        shown_net = net;
        lcd_fill(204, 8, 12, 12, net ? COL_GOOD : COL_ERR);
    }

    /* cards */
    if (s->aht_ok) {
        int32_t t10 = s->t100 / 10, h10 = s->h100 / 10;
        int32_t at10 = t10 < 0 ? -t10 : t10;
        snprintf(b, sizeof(b), "%s%ld.%ld", t10 < 0 ? "-" : "", (long)(at10 / 10), (long)(at10 % 10));
        card_value(0, b, "C", range_col(s->t100, MON_TEMP_MIN_C100, MON_TEMP_MAX_C100, 200));
        snprintf(b, sizeof(b), "%ld.%ld", (long)(h10 / 10), (long)(h10 % 10));
        card_value(1, b, "%", range_col(s->h100, MON_HUM_MIN_H100, MON_HUM_MAX_H100, 500));
    } else {
        card_value(0, "ERR", "", COL_ERR);
        card_value(1, "ERR", "", COL_ERR);
    }
    if (s->als_ok) {
        snprintf(b, sizeof(b), "%lu", (unsigned long)(s->lux100 / 100));
        card_value(2, b, "LX", COL_TXT);
        snprintf(b, sizeof(b), "%u", (unsigned)s->ps);
        card_value(3, b, "", COL_TXT);
    } else {
        card_value(2, "ERR", "", COL_ERR);
        card_value(3, "ERR", "", COL_ERR);
    }

    /* chips */
    int mo = s->imu_ok ? (s->motion ? 1 : 0) : 2;
    if (mo != shown_motion) {
        shown_motion = mo;
        if (mo == 1) {
            chip_draw(4, "MOVING", COL_YEL, COL_DARK);
        } else if (mo == 0) {
            chip_draw(4, "STILL", COL_CARD, COL_TXT);
        } else {
            chip_draw(4, "IMU ERR", COL_ERR, COL_DARK);
        }
    }
    if (cry != shown_cry) {
        shown_cry = cry;
        if (cry) {
            chip_draw(122, "CRY YES", COL_ERR, COL_DARK);
        } else {
            chip_draw(122, "CRY NO", COL_CARD, COL_TXT);
        }
    }

    /* data age and hints, small text on the page background */
    char l[48];
    uint16_t c;
    if (s->update_tick == 0) {
        snprintf(l, sizeof(l), "NO DATA YET");
        c = COL_DIM;
    } else {
        uint32_t age = now - s->update_tick;
        if (age > STALE_AFTER_MS) {
            snprintf(l, sizeof(l), "STALE %lu S", (unsigned long)(age / 1000U));
            c = COL_ERR;
        } else {
            snprintf(l, sizeof(l), "UPDATED %lu S AGO", (unsigned long)(age / 1000U));
            c = COL_GOOD;
        }
    }
    char pad[48];
    snprintf(pad, sizeof(pad), "%-40.40s", l);
    lcd_text(4, 214, pad, 1, c, COL_BG);
    lcd_text(4, 226, "UP TEST   DOWN ACK   RIGHT REC", 1, COL_DIM, COL_BG);
}

#ifndef LCD_HOST_TEST
static void DisplayTask(void *arg)
{
    (void)arg;
    lcd_init();
    screen_static();
    HAL_GPIO_WritePin(GPIOF, GPIO_PIN_9, GPIO_PIN_SET);      /* backlight on */

    TickType_t last = xTaskGetTickCount();
    for (;;) {
        status_t s;
        status_get(&s);
        screen_update(&s, (uint32_t)xTaskGetTickCount(), alert_is_active(), alert_reason(), net_is_up(),
                      audio_cry_state());
        wdg_checkin(WDG_LCD);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(500));
    }
}

void lcd_start(void)
{
    xTaskCreate(DisplayTask, "lcd", 640, NULL, 1, NULL);
}
#endif
