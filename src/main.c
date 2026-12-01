#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "aht10.h"
#include "ap3216c.h"
#include "icm20608.h"
#include "alert.h"
#include "log.h"
#include "status.h"
#include "lcd.h"
#include "watchdog.h"
#include "monitor.h"
#include "net.h"
#include "ctrl.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* Onboard user LEDs (confirmed on our board): PF12 red, PF11 second LED */
#define LED_A_PIN  GPIO_PIN_12
#define LED_B_PIN  GPIO_PIN_11

/* Serial log: USART1 on PA9 (TX) / PA10 (RX), 115200 8N1.
 * Confirmed on our board: goes through the ST-Link virtual COM port
 * on the USB-DBG connector. */
static UART_HandleTypeDef huart1;
static SemaphoreHandle_t log_mutex;   /* several tasks share the serial port */

extern void xPortSysTickHandler(void);

void SysTick_Handler(void)
{
    HAL_IncTick();
    if (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
        xPortSysTickHandler();
    }
}

static void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};

    __HAL_RCC_PWR_CLK_ENABLE();
    __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState       = RCC_HSE_ON;
    osc.PLL.PLLState   = RCC_PLL_ON;
    osc.PLL.PLLSource  = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLM       = 8;
    osc.PLL.PLLN       = 336;
    osc.PLL.PLLP       = RCC_PLLP_DIV2;
    osc.PLL.PLLQ       = 7;
    HAL_RCC_OscConfig(&osc);

    clk.ClockType      = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                         RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource   = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider  = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV4;
    clk.APB2CLKDivider = RCC_HCLK_DIV2;
    HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_5);
}

static void LedInit(void)
{
    GPIO_InitTypeDef g = {0};
    __HAL_RCC_GPIOF_CLK_ENABLE();
    g.Pin   = LED_A_PIN | LED_B_PIN;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOF, &g);

    /* both off at start: LED_B (PF11) is the heartbeat, LED_A (PF12, red)
     * is the alert LED driven by ui.c */
    HAL_GPIO_WritePin(GPIOF, LED_A_PIN | LED_B_PIN, GPIO_PIN_RESET);
}

static void UartInit(void)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();

    g.Pin       = GPIO_PIN_9 | GPIO_PIN_10;
    g.Mode      = GPIO_MODE_AF_PP;
    g.Pull      = GPIO_PULLUP;
    g.Speed     = GPIO_SPEED_FREQ_VERY_HIGH;
    g.Alternate = GPIO_AF7_USART1;
    HAL_GPIO_Init(GPIOA, &g);

    huart1.Instance          = USART1;
    huart1.Init.BaudRate     = 115200;
    huart1.Init.WordLength   = UART_WORDLENGTH_8B;
    huart1.Init.StopBits     = UART_STOPBITS_1;
    huart1.Init.Parity       = UART_PARITY_NONE;
    huart1.Init.Mode         = UART_MODE_TX_RX;
    huart1.Init.HwFlowCtl    = UART_HWCONTROL_NONE;
    huart1.Init.OverSampling = UART_OVERSAMPLING_16;
    HAL_UART_Init(&huart1);
}

/* printf-style logging to the serial port. One line per call, max 128 bytes. */
void log_printf(const char *fmt, ...)
{
    char buf[128];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if (n > (int)sizeof(buf)) {
        n = (int)sizeof(buf);
    }
    int use_lock = (log_mutex != NULL) &&
                   (xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED);
    if (use_lock) {
        xSemaphoreTake(log_mutex, portMAX_DELAY);
    }
    HAL_UART_Transmit(&huart1, (uint8_t *)buf, (uint16_t)n, 100);
    if (use_lock) {
        xSemaphoreGive(log_mutex);
    }
}

static void BlinkTask(void *arg)
{
    (void)arg;
    for (;;) {
        if (!alert_is_active()) {               /* during an alert ui.c sets the light colour */
            HAL_GPIO_TogglePin(GPIOF, LED_B_PIN);   /* heartbeat (green) */
        }
        vTaskDelay(pdMS_TO_TICKS(500));
    }
}

static void LogTask(void *arg)
{
    (void)arg;
    uint32_t n = 0;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        log_printf("[%lu ms] tick %lu, free heap %u, log stack min %u words\r\n",
                   (unsigned long)xTaskGetTickCount(),
                   (unsigned long)n++,
                   (unsigned)xPortGetFreeHeapSize(),
                   (unsigned)uxTaskGetStackHighWaterMark(NULL));
        wdg_checkin(WDG_LOG);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(1000));
    }
}

static void SensorTask(void *arg)
{
    (void)arg;
    int rc = aht10_init();
    if (rc != 0) {
        log_printf("AHT10 init error %d\r\n", rc);
    }
    rc = ap3216c_init();
    if (rc != 0) {
        log_printf("AP3216C init error %d\r\n", rc);
    }
    rc = icm20608_init();
    if (rc != 0) {
        log_printf("ICM20608 init error %d (WHO_AM_I 0x%02X)\r\n", rc, icm20608_last_id());
    } else {
        log_printf("ICM20608 ok (WHO_AM_I 0x%02X)\r\n", icm20608_last_id());
    }
    status_t st = {0};
    monitor_t mon;
    monitor_init(&mon);
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        int32_t t = 0, h = 0;
        rc = aht10_read(&t, &h);
        st.aht_ok = (rc == 0);
        if (rc == 0) {
            st.t100 = t;
            st.h100 = h;
            log_printf("AHT10: %ld.%02ld C, %ld.%02ld %%RH\r\n",
                       (long)(t / 100), (long)(t % 100 < 0 ? -(t % 100) : t % 100),
                       (long)(h / 100), (long)(h % 100));
        } else {
            log_printf("AHT10 read error %d\r\n", rc);
        }

        uint32_t lux100 = 0;
        uint16_t ps = 0, ir = 0;
        rc = ap3216c_read(&lux100, &ps, &ir);
        st.als_ok = (rc == 0);
        if (rc == 0) {
            st.lux100 = lux100;
            st.ps = ps;
            st.ir = ir;
            log_printf("AP3216C: %lu.%02lu lux, prox %u, ir %u\r\n",
                       (unsigned long)(lux100 / 100), (unsigned long)(lux100 % 100),
                       (unsigned)ps, (unsigned)ir);
        } else {
            log_printf("AP3216C read error %d\r\n", rc);
        }

        int16_t acc[3] = {0}, gyro[3] = {0};
        rc = icm20608_read(acc, gyro);
        st.imu_ok = (rc == 0);
        if (rc == 0) {
            /* motion = total acceleration differs from 1 g by > 0.2 g,
             * or rotating faster than 30 deg/s on any axis */
            int32_t mag2 = (int32_t)acc[0] * acc[0] + (int32_t)acc[1] * acc[1] +
                           (int32_t)acc[2] * acc[2];
            int32_t mag = 0;
            while ((mag + 1) * (mag + 1) <= mag2) {
                mag++;
            }
            int32_t dev = mag > 1000 ? mag - 1000 : 1000 - mag;
            int moving = (dev > 200);
            for (int i = 0; i < 3; i++) {
                int32_t g = gyro[i] < 0 ? -gyro[i] : gyro[i];
                if (g > 300) {
                    moving = 1;
                }
            }
            for (int i = 0; i < 3; i++) {
                st.acc_mg[i] = acc[i];
                st.gyro_dps10[i] = gyro[i];
            }
            st.mag_mg = (uint32_t)mag;
            st.motion = moving;
            log_printf("ICM20608: acc mg %d %d %d, gyro dps*10 %d %d %d, motion %d\r\n",
                       acc[0], acc[1], acc[2], gyro[0], gyro[1], gyro[2], moving);
        } else {
            log_printf("ICM20608 read error %d\r\n", rc);
        }
        st.update_tick = xTaskGetTickCount();
        status_set(&st);

        /* local alert rules (thresholds in monitor.h) */
        int cond = monitor_eval(&mon, &st,
                                (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS,
                                alert_is_active());
        if (cond >= 0) {
            alert_raise(monitor_name(cond));
        }

        if (wdg_test_hang_requested()) {
            for (;;) { }                   /* simulated stuck task */
        }
        wdg_checkin(WDG_SENSOR);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(2000));
    }
}

/* FreeRTOS hooks (enabled in FreeRTOSConfig.h) */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    taskDISABLE_INTERRUPTS();
    for (;;) { }
}

void vApplicationMallocFailedHook(void)
{
    taskDISABLE_INTERRUPTS();
    for (;;) { }
}

int main(void)
{
    HAL_Init();
    SystemClock_Config();
    LedInit();
    UartInit();

    log_mutex = xSemaphoreCreateMutex();
    log_printf("\r\nbca182-study-room-monitor boot\r\n");
    wdg_report_reset_cause();

    xTaskCreate(BlinkTask, "blink", 256, NULL, 1, NULL);
    xTaskCreate(LogTask,   "log",   512, NULL, 1, NULL);
    xTaskCreate(SensorTask, "sensor", 512, NULL, 2, NULL);
    net_start();
    ui_start();
    lcd_start();
    wdg_start();
    vTaskStartScheduler();

    for (;;) { }
}
