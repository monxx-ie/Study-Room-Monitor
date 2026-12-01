#include "watchdog.h"
#include "log.h"
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"

#define SUPERVISOR_PERIOD_MS  3000   /* slowest task (sensor) checks in every 2 s */
#define IWDG_RELOAD           4000   /* LSI ~32 kHz / 64 = 500 Hz -> about 8 s */

static volatile unsigned checkins;
static volatile int hang_requested;

void wdg_checkin(unsigned bit)
{
    taskENTER_CRITICAL();
    checkins |= bit;
    taskEXIT_CRITICAL();
}

void wdg_test_request_hang(void)
{
    hang_requested = 1;
    log_printf("WDG test: sensor task will hang now\r\n");
}

int wdg_test_hang_requested(void)
{
    return hang_requested;
}

void wdg_report_reset_cause(void)
{
    uint32_t csr = RCC->CSR;
    const char *cause = "unknown";
    if (csr & RCC_CSR_IWDGRSTF)      cause = "WATCHDOG (a task was stuck)";
    else if (csr & RCC_CSR_WWDGRSTF) cause = "window watchdog";
    else if (csr & RCC_CSR_SFTRSTF)  cause = "software reset";
    else if (csr & RCC_CSR_PORRSTF)  cause = "power on";
    else if (csr & RCC_CSR_BORRSTF)  cause = "brown-out";
    else if (csr & RCC_CSR_PINRSTF)  cause = "reset button";
    log_printf("Reset cause: %s\r\n", cause);
    RCC->CSR |= RCC_CSR_RMVF;        /* clear the flags for next time */
}

static void iwdg_start(void)
{
    DBGMCU->APB1FZ |= DBGMCU_APB1_FZ_DBG_IWDG_STOP;   /* pause while debugging */
    IWDG->KR  = 0x5555;                                /* unlock PR and RLR */
    IWDG->PR  = 4;                                     /* prescaler /64 */
    IWDG->RLR = IWDG_RELOAD;
    for (volatile int i = 0; i < 1000000 && IWDG->SR != 0; i++) { }
    IWDG->KR  = 0xAAAA;                                /* load reload value */
    IWDG->KR  = 0xCCCC;                                /* start */
}

static void SupervisorTask(void *arg)
{
    (void)arg;
    TickType_t last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(SUPERVISOR_PERIOD_MS));

        taskENTER_CRITICAL();
        unsigned seen = checkins;
        checkins = 0;
        taskEXIT_CRITICAL();

        if ((seen & WDG_ALL) == WDG_ALL) {
            IWDG->KR = 0xAAAA;                         /* feed */
        } else {
            unsigned missing = WDG_ALL & ~seen;
            log_printf("WDG: not feeding, missing:%s%s%s%s -> reset soon\r\n",
                       (missing & WDG_SENSOR) ? " sensor" : "",
                       (missing & WDG_UI)     ? " ui"     : "",
                       (missing & WDG_LCD)    ? " lcd"    : "",
                       (missing & WDG_LOG)    ? " log"    : "");
        }
    }
}

void wdg_start(void)
{
    iwdg_start();
    xTaskCreate(SupervisorTask, "wdg", 384, NULL, 3, NULL);
}
