#include "status.h"
#include "FreeRTOS.h"
#include "task.h"

static status_t shared;

void status_set(const status_t *s)
{
    taskENTER_CRITICAL();
    shared = *s;
    taskEXIT_CRITICAL();
}

void status_get(status_t *s)
{
    taskENTER_CRITICAL();
    *s = shared;
    taskEXIT_CRITICAL();
}
