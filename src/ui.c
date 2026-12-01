#include "alert.h"
#include "ctrl.h"
#include "log.h"
#include "watchdog.h"
#include "stm32f4xx_hal.h"
#include "FreeRTOS.h"
#include "task.h"
#include <string.h>

#define NUM_KEYS 4

typedef struct {
    uint16_t    pin;      /* on GPIOC */
    const char *name;
} Key;

static const Key keys[NUM_KEYS] = {
    { GPIO_PIN_5, "UP"    },
    { GPIO_PIN_1, "DOWN"  },
    { GPIO_PIN_0, "LEFT"  },
    { GPIO_PIN_4, "RIGHT" },
};

#define BUZZER_PIN  GPIO_PIN_0    /* GPIOB */
#define RED_LED_PIN   GPIO_PIN_12   /* GPIOF: red channel of the big light */
#define GREEN_LED_PIN GPIO_PIN_11   /* GPIOF: green channel (the heartbeat in main.c uses it too) */

static volatile int alert_active;
static char reason_buf[24];

/* remote control state (see ctrl.h for the priority rules) */
static volatile int       remote_led_mode;        /* ctrl_led_mode_t */
static volatile int       remote_buzzer_on;
static volatile TickType_t remote_buzzer_until;
static volatile int       local_lock;
static volatile TickType_t local_lock_until;

const char *alert_reason(void)
{
    return alert_active ? reason_buf : "";
}

void alert_raise(const char *reason)
{
    if (!alert_active) {
        unsigned i = 0;
        if (reason) {
            for (; i < sizeof(reason_buf) - 1 && reason[i]; i++) {
                reason_buf[i] = reason[i];
            }
        }
        reason_buf[i] = '\0';
        alert_active = 1;
        log_printf("ALERT raised: %s\r\n", reason ? reason : "(none)");
    }
}

void alert_ack(void)
{
    if (alert_active) {
        alert_active = 0;
        log_printf("ALERT acknowledged\r\n");
    }
}

int alert_is_active(void)
{
    return alert_active;
}

static void buzzer_set(int on)
{
    HAL_GPIO_WritePin(GPIOB, BUZZER_PIN, on ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* ---------- remote control interface (ctrl.h) ---------- */
void ctrl_set_led_mode(int mode)
{
    if (mode >= CTRL_LED_AUTO && mode <= CTRL_LED_OFF) {
        remote_led_mode = mode;
    }
}

void ctrl_buzzer_pulse(uint32_t ms)
{
    if (ms > CTRL_BUZZER_MAX_MS) {
        ms = CTRL_BUZZER_MAX_MS;
    }
    remote_buzzer_until = xTaskGetTickCount() + pdMS_TO_TICKS(ms);
    remote_buzzer_on = 1;
}

void ctrl_buzzer_off(void)
{
    remote_buzzer_on = 0;
}

int ctrl_local_lock_active(void)
{
    return local_lock && (int32_t)(local_lock_until - xTaskGetTickCount()) > 0;
}

/* the ACTUAL pin levels, not the requested ones */
void ctrl_get_state(ctrl_state_t *s)
{
    s->led_mode = remote_led_mode;
    s->led_on = (HAL_GPIO_ReadPin(GPIOF, RED_LED_PIN) == GPIO_PIN_SET);
    s->buzzer_on = (HAL_GPIO_ReadPin(GPIOB, BUZZER_PIN) == GPIO_PIN_SET);
    const char *r = alert_reason();
    unsigned i = 0;
    for (; i < sizeof(s->alert) - 1 && r[i]; i++) {
        s->alert[i] = r[i];
    }
    s->alert[i] = '\0';
}

static void local_press(void)
{
    local_lock_until = xTaskGetTickCount() + pdMS_TO_TICKS(CTRL_LOCK_MS);
    local_lock = 1;
}

/* the big light: red on, green on; both on looks yellow */
static void light_set(int red, int green)
{
    HAL_GPIO_WritePin(GPIOF, RED_LED_PIN,   red   ? GPIO_PIN_SET : GPIO_PIN_RESET);
    HAL_GPIO_WritePin(GPIOF, GREEN_LED_PIN, green ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

/* Light colour per alert type (one place to change it):
 *   BABY CRY                 red, fast blink     (most urgent)
 *   TEMP HIGH / TEMP LOW     red, steady
 *   HUMID HIGH / HUMID LOW   yellow, steady
 *   SENSOR FAULT, OBSTRUCTION  yellow, slow blink
 *   anything else (test button)  red, steady
 * With no alert the heartbeat in main.c blinks the light green. */
static void light_for_alert(const char *reason, uint32_t phase)   /* phase counts 20 ms */
{
    if (strcmp(reason, "BABY CRY") == 0) {
        light_set(((phase / 5) & 1) == 0, 0);                     /* 100 ms on, 100 ms off */
    } else if (strncmp(reason, "HUMID", 5) == 0) {
        light_set(1, 1);
    } else if (strcmp(reason, "SENSOR FAULT") == 0 || strcmp(reason, "OBSTRUCTION") == 0) {
        int on = ((phase / 25) & 1) == 0;                         /* 500 ms on, 500 ms off */
        light_set(on, on);
    } else {
        light_set(1, 0);
    }
}

static int key_level(int i)
{
    return HAL_GPIO_ReadPin(GPIOC, keys[i].pin) == GPIO_PIN_SET;
}

static void UiTask(void *arg)
{
    (void)arg;
    int idle[NUM_KEYS];
    int stable[NUM_KEYS];     /* debounced "pressed" state */
    int count[NUM_KEYS];      /* consecutive samples differing from stable */
    uint32_t phase = 0;
    int applied_led_mode = CTRL_LED_AUTO;

    /* short boot beep */
    buzzer_set(1);
    light_set(1, 1);
    vTaskDelay(pdMS_TO_TICKS(100));
    buzzer_set(0);
    light_set(0, 0);

    /* The level a key has at boot is treated as "not pressed", so this works
     * for both active-low and active-high wiring. Do not hold a key at boot. */
    for (int i = 0; i < NUM_KEYS; i++) {
        idle[i] = key_level(i);
        stable[i] = 0;
        count[i] = 0;
    }
    log_printf("UI ready, key idle levels UP=%d DOWN=%d LEFT=%d RIGHT=%d\r\n",
               idle[0], idle[1], idle[2], idle[3]);

    TickType_t last = xTaskGetTickCount();
    for (;;) {
        /* buttons: debounce 2 samples (40 ms), act on press */
        for (int i = 0; i < NUM_KEYS; i++) {
            int pressed = (key_level(i) != idle[i]);
            if (pressed != stable[i]) {
                if (++count[i] >= 2) {
                    stable[i] = pressed;
                    count[i] = 0;
                    if (pressed) {
                        log_printf("BTN %s pressed\r\n", keys[i].name);
                        local_press();                 /* local wins: remote commands blocked for a while */
                        if (i == 0) {
                            alert_raise("test button");
                        } else if (i == 1) {
                            alert_ack();               /* DOWN: acknowledge, clear remote overrides */
                            remote_led_mode = CTRL_LED_AUTO;
                            remote_buzzer_on = 0;
                        } else if (i == 2) {
                            remote_led_mode = (remote_led_mode + 1) % 3;   /* LEFT: AUTO -> ON -> OFF */
                            log_printf("LED mode now %d (0 auto, 1 on, 2 off)\r\n", (int)remote_led_mode);
                        } else if (i == 3) {
                            remote_buzzer_on = 0;      /* RIGHT: cancel a remote buzzer request */
                        }
                    }
                }
            } else {
                count[i] = 0;
            }
        }

        /* buzzer: 200 ms on, 200 ms off, until acknowledged; the light has its own pattern */
        if (alert_active) {
            buzzer_set(((phase / 10) & 1) == 0);
            light_for_alert(reason_buf, phase);
            phase++;
        } else {
            /* no local alert: remote requests apply (lowest priority) */
            int bz = remote_buzzer_on && ((int32_t)(remote_buzzer_until - xTaskGetTickCount()) > 0);
            if (!bz) {
                remote_buzzer_on = 0;            /* request ran out */
            }
            buzzer_set(bz);
            if (phase != 0) {
                light_set(0, 0);                 /* alert just ended: the heartbeat takes over */
            }
            phase = 0;
            int m = remote_led_mode;
            if (m == CTRL_LED_ON) {
                HAL_GPIO_WritePin(GPIOF, RED_LED_PIN, GPIO_PIN_SET);
            } else if (m == CTRL_LED_OFF || applied_led_mode != CTRL_LED_AUTO) {
                HAL_GPIO_WritePin(GPIOF, RED_LED_PIN, GPIO_PIN_RESET);   /* OFF, or just left ON */
            }
            applied_led_mode = m;
        }

        wdg_checkin(WDG_UI);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(20));
    }
}

void ui_start(void)
{
    GPIO_InitTypeDef g = {0};

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();

    g.Pin   = GPIO_PIN_5 | GPIO_PIN_1 | GPIO_PIN_0 | GPIO_PIN_4;
    g.Mode  = GPIO_MODE_INPUT;
    g.Pull  = GPIO_PULLUP;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(GPIOC, &g);

    g.Pin   = BUZZER_PIN;
    g.Mode  = GPIO_MODE_OUTPUT_PP;
    g.Pull  = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOB, &g);
    HAL_GPIO_WritePin(GPIOB, BUZZER_PIN, GPIO_PIN_RESET);

    g.Pin   = RED_LED_PIN | GREEN_LED_PIN;
    HAL_GPIO_Init(GPIOF, &g);
    HAL_GPIO_WritePin(GPIOF, RED_LED_PIN | GREEN_LED_PIN, GPIO_PIN_RESET);

    xTaskCreate(UiTask, "ui", 384, NULL, 2, NULL);
}
