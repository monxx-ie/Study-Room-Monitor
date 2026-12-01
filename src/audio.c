#include "audio.h"
#include "es8388.h"
#include "ccm.h"
#include "cry.h"
#include "alert.h"
#include "log.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "stm32f4xx_hal.h"

/* Pins (Spark-1 schematic V1.0, I2S3 block):
 *   PC7 MCK (AF6), PB3 SCK/BCLK (AF6), PA15 WS/LRCK (AF6),
 *   PB5 SD to codec DAC (AF6, unused), PB4 I2S3ext_SD = codec ADC data in (AF7).
 * I2S3 is the clock master and only generates MCLK, BCLK and LRCK. The ADC data
 * arrives on the I2S3ext half (slave receive) and is moved by DMA1 stream 2
 * (channel 2 = I2S3_EXT_RX) into a circular buffer. */

#define FS_HZ           16000
#define HALF_FRAMES     512                      /* 32 ms per block */
#define BUF_SAMPLES     (2 * HALF_FRAMES * 2)    /* two halves, stereo */

static int16_t rx_buf[BUF_SAMPLES] __attribute__((aligned(4)));
static DMA_HandleTypeDef hdma_rx;
static QueueHandle_t blk_q;                      /* half index (0/1) from the DMA interrupt */
static volatile uint32_t isr_overruns;
static audio_level_t level;
static volatile uint32_t isr_count;

/* ---------- recording for the ML team ----------
 * 2 s of the left channel (16 kHz, 16-bit mono) are copied into the 64 KB
 * core-coupled RAM (0x10000000, CPU only; region B is shared with the TLS memory through
 * ccm_b_take/ccm_b_give, so uploads pause while a recording is being sent), then sent
 * over the serial port as text lines "AUD <offset> <hex>". tools/record_wav.py
 * turns them into a .wav file. */
#define REC_SAMPLES     32000
static int16_t *rec_buf;                         /* CCM RAM while a recording is running */
#define REC_BASE        rec_buf
static volatile uint8_t cry_state;               /* see "cry detection" below */
static uint32_t cry_fill;                        /* samples of the current 1 s window */
static volatile uint8_t rec_request;
static uint32_t rec_pos;                         /* samples captured, 0 = idle */
static uint8_t rec_active;

void audio_record_request(void)
{
    rec_request = 1;
}

static void rec_dump(void)
{
    const uint8_t *b = (const uint8_t *)REC_BASE;
    const uint32_t total = REC_SAMPLES * 2U;
    uint32_t sum = 0;
    static const char hx[] = "0123456789ABCDEF";
    log_printf("REC begin rate 16000 bits 16 channels 1 bytes %lu\r\n", (unsigned long)total);
    for (uint32_t off = 0; off < total; off += 32) {
        char hex[65];
        for (uint32_t i = 0; i < 32; i++) {
            uint8_t v = b[off + i];
            sum += v;
            hex[2 * i]     = hx[v >> 4];
            hex[2 * i + 1] = hx[v & 15];
        }
        hex[64] = '\0';
        log_printf("AUD %04lX %s\r\n", (unsigned long)off, hex);
        vTaskDelay(pdMS_TO_TICKS(2));            /* let the other tasks log too, or the watchdog bites */
    }
    log_printf("REC end sum %lu\r\n", (unsigned long)sum);
}

/* ---------- cry detection ----------
 * The window buffer and all working memory of cry.c live in CCM region A (40 KB). */
#define CRY_THRESHOLD     0.70f   /* from B: FEATURE_SETTINGS.txt, default decision threshold */
#define CRY_VOTES_NEEDED  2                      /* of the last 3 windows */
#define CRY_COOLDOWN_MS   30000
static uint8_t cry_hist;                         /* bit 0 = newest window */
static uint8_t cry_we_raised;
static TickType_t cry_pause_until;

int audio_cry_state(void)
{
    return cry_state;
}

static void cry_step(const int16_t *blk)
{
    TickType_t now = xTaskGetTickCount();
    if (cry_we_raised && !alert_is_active()) {   /* the caregiver acknowledged our alert */
        cry_we_raised = 0;
        cry_state = 0;
        cry_hist = 0;
        cry_fill = 0;
        cry_pause_until = now + pdMS_TO_TICKS(CRY_COOLDOWN_MS);
        log_printf("CRY: acknowledged, detection paused 30 s\r\n");
    }
    if (alert_is_active() || (int32_t)(now - cry_pause_until) < 0) {
        cry_fill = 0;                            /* buzzer or cool-down: do not listen */
        return;
    }
    int16_t *win = (int16_t *)ccm_a();
    for (int i = 0; i < HALF_FRAMES && cry_fill < CRY_WINDOW_SAMPLES; i++) {
        win[cry_fill++] = blk[2 * i];
    }
    if (cry_fill < CRY_WINDOW_SAMPLES) {
        return;
    }
    cry_fill = 0;
    int32_t wpk = 0;                             /* peak of the window, measured before cry.c reuses the memory */
    for (uint32_t i = 0; i < CRY_WINDOW_SAMPLES; i += 4) {
        int32_t a = win[i] < 0 ? -win[i] : win[i];
        if (a > wpk) {
            wpk = a;
        }
    }
    uint32_t c0 = DWT->CYCCNT;
    cry_result_t r;
    cry_classify(win, &r);
    uint32_t ms = (DWT->CYCCNT - c0) / (SystemCoreClock / 1000U);
    int vote = r.prob >= CRY_THRESHOLD;
    cry_hist = (uint8_t)(((cry_hist << 1) | (uint8_t)vote) & 7U);
    int votes = (cry_hist & 1) + ((cry_hist >> 1) & 1) + ((cry_hist >> 2) & 1);
    int p100 = (int)(r.prob * 100.0f + 0.5f);
    log_printf("CRY: p 0.%02d %s votes %d/3 (%lu ms) q %d win peak %ld\r\n", p100 > 99 ? 99 : p100, vote ? "CRY" : "no",
               votes, (unsigned long)ms, (int)r.q_logit, (long)wpk);
    if (votes >= CRY_VOTES_NEEDED && !cry_state) {
        cry_state = 1;
        alert_raise("BABY CRY");
        cry_we_raised = 1;
        log_printf("CRY: detected\r\n");
    } else if (votes < CRY_VOTES_NEEDED) {
        cry_state = 0;
    }
}

/* ---------- DMA interrupt ---------- */
void DMA1_Stream2_IRQHandler(void)
{
    HAL_DMA_IRQHandler(&hdma_rx);
}

static void post_half(uint8_t half)
{
    BaseType_t woken = pdFALSE;
    isr_count++;
    if (xQueueSendFromISR(blk_q, &half, &woken) != pdTRUE) {
        isr_overruns++;
    }
    portYIELD_FROM_ISR(woken);
}

static void half_cb(DMA_HandleTypeDef *h)
{
    (void)h;
    post_half(0);
}

static void full_cb(DMA_HandleTypeDef *h)
{
    (void)h;
    post_half(1);
}

/* ---------- hardware start ---------- */
static void gpio_init(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    g.Mode  = GPIO_MODE_AF_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_VERY_HIGH;

    g.Pin = GPIO_PIN_7;                          /* MCK */
    g.Alternate = GPIO_AF6_SPI3;
    HAL_GPIO_Init(GPIOC, &g);

    g.Pin = GPIO_PIN_3 | GPIO_PIN_5;             /* SCK, SD */
    g.Alternate = GPIO_AF6_SPI3;
    HAL_GPIO_Init(GPIOB, &g);

    g.Pin = GPIO_PIN_15;                         /* WS */
    g.Alternate = GPIO_AF6_SPI3;
    HAL_GPIO_Init(GPIOA, &g);

    g.Pin = GPIO_PIN_4;                          /* ADC data in (I2S3ext_SD) */
    g.Mode = GPIO_MODE_AF_PP;
    g.Pull = GPIO_PULLDOWN;
    g.Alternate = GPIO_AF7_I2S3ext;
    HAL_GPIO_Init(GPIOB, &g);
}

/* I2S clock: HSE 8 MHz / PLLM 8 = 1 MHz, x213 = 213 MHz, /4 = 53.25 MHz.
 * MCLK = 53.25 MHz / 13 = 4.0962 MHz = 256 x 16.0008 kHz (error 0.005 %).
 * Divider: I2SDIV = 6, ODD = 1 -> 2*6+1 = 13. */
static int clocks_init(void)
{
    RCC_PeriphCLKInitTypeDef pc = {0};
    pc.PeriphClockSelection = RCC_PERIPHCLK_I2S;
    pc.PLLI2S.PLLI2SN = 213;
    pc.PLLI2S.PLLI2SR = 4;
    if (HAL_RCCEx_PeriphCLKConfig(&pc) != HAL_OK) {
        return -1;
    }
    __HAL_RCC_SPI3_CLK_ENABLE();                 /* also clocks I2S3ext */
    __HAL_RCC_DMA1_CLK_ENABLE();
    return 0;
}

/* Master half: starts MCLK, BCLK and LRCK. It is set to master RECEIVE because
 * a receiving master generates its clocks as soon as it is enabled. Its own
 * data (pin PB5) is never read, it is only the clock source. */
static void i2s_master_start(void)
{
    SPI3->I2SCFGR = 0;
    SPI3->I2SPR = 6U | SPI_I2SPR_ODD | SPI_I2SPR_MCKOE;
    /* I2S mode, master receive, Philips, 16-bit data in 16-bit frame, clock idle low */
    SPI3->I2SCFGR = SPI_I2SCFGR_I2SMOD | (3U << SPI_I2SCFGR_I2SCFG_Pos);
    SPI3->I2SCFGR |= SPI_I2SCFGR_I2SE;
}

static int dma_start(void)
{
    /* slave receive half */
    I2S3ext->I2SCFGR = 0;
    I2S3ext->I2SCFGR = SPI_I2SCFGR_I2SMOD | (1U << SPI_I2SCFGR_I2SCFG_Pos);

    hdma_rx.Instance                 = DMA1_Stream2;
    hdma_rx.Init.Channel             = DMA_CHANNEL_2;
    hdma_rx.Init.Direction           = DMA_PERIPH_TO_MEMORY;
    hdma_rx.Init.PeriphInc           = DMA_PINC_DISABLE;
    hdma_rx.Init.MemInc              = DMA_MINC_ENABLE;
    hdma_rx.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_rx.Init.MemDataAlignment    = DMA_MDATAALIGN_HALFWORD;
    hdma_rx.Init.Mode                = DMA_CIRCULAR;
    hdma_rx.Init.Priority            = DMA_PRIORITY_HIGH;
    hdma_rx.Init.FIFOMode            = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_rx) != HAL_OK) {
        return -2;
    }
    hdma_rx.XferHalfCpltCallback = half_cb;
    hdma_rx.XferCpltCallback     = full_cb;
    HAL_NVIC_SetPriority(DMA1_Stream2_IRQn, 6, 0);   /* 6: allowed to use FromISR calls */
    HAL_NVIC_EnableIRQ(DMA1_Stream2_IRQn);
    if (HAL_DMA_Start_IT(&hdma_rx, (uint32_t)&I2S3ext->DR, (uint32_t)rx_buf, BUF_SAMPLES) != HAL_OK) {
        return -3;
    }
    I2S3ext->CR2 |= SPI_CR2_RXDMAEN;
    I2S3ext->I2SCFGR |= SPI_I2SCFGR_I2SE;
    return 0;
}

/* ---------- level measurement ---------- */
static int16_t db_x10(uint32_t rms)
{
    if (rms == 0) {
        return -990;
    }
    uint32_t bits = 31U - (uint32_t)__builtin_clz(rms);          /* floor(log2) */
    uint32_t frac = bits >= 8 ? ((rms - (1U << bits)) >> (bits - 8)) : ((rms - (1U << bits)) << (8 - bits));
    int32_t l2x256 = (int32_t)(bits * 256U + frac);              /* log2(rms) * 256 */
    return (int16_t)(((l2x256 - 15 * 256) * 602) / 2560);       /* 6.0206 dB per bit */
}

static void analyse(const int16_t *blk)
{
    uint64_t sum = 0;
    uint32_t peak = 0;
    for (int i = 0; i < HALF_FRAMES; i++) {
        int32_t s = blk[2 * i];                                  /* left channel */
        uint32_t a = (uint32_t)(s < 0 ? -s : s);
        if (a > peak) {
            peak = a;
        }
        sum += (uint64_t)((int64_t)s * s);
    }
    uint32_t mean = (uint32_t)(sum / HALF_FRAMES);
    uint32_t rms = 0;                                            /* integer square root */
    for (uint32_t bit = 1U << 15; bit != 0; bit >>= 1) {
        uint32_t t = rms | bit;
        if (t * t <= mean) {
            rms = t;
        }
    }
    taskENTER_CRITICAL();
    level.rms = (uint16_t)rms;
    level.peak = (uint16_t)(peak > 32767 ? 32767 : peak);
    level.db_x10 = db_x10(rms);
    level.blocks++;
    level.overruns = isr_overruns;
    level.running = 1;
    taskEXIT_CRITICAL();
}

void audio_get_level(audio_level_t *out)
{
    taskENTER_CRITICAL();
    *out = level;
    taskEXIT_CRITICAL();
}

static void audio_task(void *arg)
{
    (void)arg;
    uint32_t n = 0;
    uint32_t zero_blocks = 0;
    uint32_t wmax_rms = 0, wmax_peak = 0;          /* loudest block in the current second */
    for (;;) {
        uint8_t half;
        if (xQueueReceive(blk_q, &half, pdMS_TO_TICKS(1000)) != pdTRUE) {
            log_printf("MIC: no audio blocks (DMA interrupts %lu)\r\n", (unsigned long)isr_count);
            continue;
        }
        const int16_t *blk = &rx_buf[(half ? HALF_FRAMES : 0) * 2];
        analyse(blk);
        if (rec_request && !rec_active) {
            rec_request = 0;
            rec_buf = ccm_b_take(4000) ? (int16_t *)CCM_BASE : NULL;   /* may wait for an upload to finish */
            cry_fill = 0;
            if (rec_buf == NULL) {
                log_printf("REC: memory busy, press again\r\n");
            } else {
                rec_active = 1;
                rec_pos = 0;
                log_printf("REC: recording 2 s now, make the sound\r\n");
            }
        }
        if (rec_active) {
            for (int i = 0; i < HALF_FRAMES && rec_pos < REC_SAMPLES; i++) {
                REC_BASE[rec_pos++] = blk[2 * i];
            }
            if (rec_pos >= REC_SAMPLES) {
                rec_active = 0;
                log_printf("REC: done, sending (about 20 s), do not press reset\r\n");
                rec_dump();
                ccm_b_give();
                rec_buf = NULL;
                while (xQueueReceive(blk_q, &half, 0) == pdTRUE) {   /* drop blocks missed meanwhile */
                }
                continue;
            }
        }
        if (!rec_active) {
            uint32_t before = cry_fill;
            cry_step(blk);
            if (before > 0 && cry_fill == 0) {                   /* a window was just processed (about 100 ms) */
                while (xQueueReceive(blk_q, &half, 0) == pdTRUE) {   /* drop the blocks that piled up */
                }
            }
        }
        audio_level_t l;
        audio_get_level(&l);
        if (l.rms > wmax_rms) {
            wmax_rms = l.rms;
        }
        if (l.peak > wmax_peak) {
            wmax_peak = l.peak;
        }
        if (l.peak == 0) {
            zero_blocks++;
        } else {
            zero_blocks = 0;
        }
        if ((++n % 31) == 0) {                                   /* about once a second */
            int d = db_x10(wmax_rms);
            int ad = d < 0 ? -d : d;
            log_printf("MIC: loudest 32 ms: rms %u peak %u level %s%d.%d dBFS%s, overruns %lu\r\n",
                       (unsigned)wmax_rms, (unsigned)wmax_peak, d < 0 ? "-" : "", ad / 10, ad % 10,
                       zero_blocks > 31 ? " (all zero: no data from codec)" : "",
                       (unsigned long)l.overruns);
            wmax_rms = 0;
            wmax_peak = 0;
        }
    }
}

int audio_init(void)
{
    blk_q = xQueueCreate(8, sizeof(uint8_t));
    if (blk_q == NULL) {
        return -4;
    }
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;     /* cycle counter, used to time the classifier */
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    gpio_init();
    int rc = clocks_init();
    if (rc != 0) {
        log_printf("MIC: I2S clock setup failed (%d)\r\n", rc);
        return rc;
    }
    i2s_master_start();                          /* MCLK/BCLK/LRCK running */
    vTaskDelay(pdMS_TO_TICKS(20));               /* codec needs MCLK before it is configured */
    rc = es8388_init_record();
    if (rc != 0) {
        log_printf("MIC: codec init problem (%d), continuing anyway\r\n", rc);
    }
    int rc2 = dma_start();
    if (rc2 != 0) {
        log_printf("MIC: DMA start failed (%d)\r\n", rc2);
        return rc2;
    }
    if (xTaskCreate(audio_task, "audio", 768, NULL, 2, NULL) != pdPASS) {
        return -5;
    }
    log_printf("MIC: started, 16 kHz\r\n");
    return rc;
}
