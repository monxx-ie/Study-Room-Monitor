#ifndef CTRL_H
#define CTRL_H

#include <stdint.h>

/* Remote control of the board outputs (indicator LED and buzzer) and the
 * rules that decide who wins when several sources want the same output.
 *
 * Priority, highest first (documented in README.md):
 *   1. Local buttons. Any button press locks remote commands for CTRL_LOCK_MS
 *      (they are rejected with reason "local_lock").
 *        DOWN  = acknowledge the alert, remote overrides cleared (LED AUTO, buzzer off)
 *        LEFT  = cycle the indicator LED mode AUTO -> ON -> OFF
 *        RIGHT = cancel a remote buzzer request
 *        UP    = raise a test alert
 *   2. Local sensor alert (buzzer + red/green light pattern from monitor.c).
 *      While an alert is active it drives the outputs. A remote command is
 *      still accepted, but only shows once the alert ends; the acknowledgment
 *      reports the ACTUAL pin state, never just the requested one.
 *   3. Remote MQTT command. */

typedef enum {
    CTRL_LED_AUTO = 0,   /* normal behaviour: red LED only during alerts */
    CTRL_LED_ON   = 1,   /* red LED steady on (when no alert is active) */
    CTRL_LED_OFF  = 2    /* red LED forced off (when no alert is active) */
} ctrl_led_mode_t;

#define CTRL_BUZZER_MAX_MS  10000u   /* a remote buzzer request never lasts longer */
#define CTRL_LOCK_MS         5000u   /* remote commands rejected this long after a button press */

typedef struct {
    int  led_mode;       /* requested mode, ctrl_led_mode_t */
    int  led_on;         /* ACTUAL level of the red LED pin right now */
    int  buzzer_on;      /* ACTUAL level of the buzzer pin right now */
    char alert[24];      /* active local alert text, "" when none */
} ctrl_state_t;

void ctrl_get_state(ctrl_state_t *s);
void ctrl_set_led_mode(int mode);          /* ctrl_led_mode_t */
void ctrl_buzzer_pulse(uint32_t ms);       /* buzzer on for ms (capped), then off by itself */
void ctrl_buzzer_off(void);
int  ctrl_local_lock_active(void);         /* 1 while a recent button press blocks remote commands */

#endif
