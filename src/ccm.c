#include "ccm.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"
#include "stm32f4xx_hal.h"

static SemaphoreHandle_t lock_b;

static void ensure(void)
{
    if (lock_b == NULL) {
        taskENTER_CRITICAL();
        if (lock_b == NULL) {
            RCC->AHB1ENR |= RCC_AHB1ENR_CCMDATARAMEN;
            lock_b = xSemaphoreCreateMutex();
        }
        taskEXIT_CRITICAL();
    }
}

void *ccm_a(void)
{
    ensure();
    return CCM_BASE;
}

void *ccm_b_take(uint32_t wait_ms)
{
    ensure();
    if (lock_b == NULL) {
        return NULL;
    }
    return xSemaphoreTake(lock_b, pdMS_TO_TICKS(wait_ms)) == pdTRUE ? (void *)((uint8_t *)CCM_BASE + CCM_A_SIZE)
                                                                    : NULL;
}

void ccm_b_give(void)
{
    if (lock_b != NULL) {
        xSemaphoreGive(lock_b);
    }
}
