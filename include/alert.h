#ifndef ALERT_H
#define ALERT_H

/* Local alert output: buzzer + red LED, with button input.
 *
 * Buttons (RT-Spark README pins, active level detected at boot):
 *   UP    PC5  raise a test alert
 *   DOWN  PC1  acknowledge (silence) the alert
 *   LEFT  PC0  not used yet
 *   RIGHT PC4  not used yet
 * Buzzer: PB0 (from our earlier project's README, to be confirmed).
 * Red LED: PF12. The yellow LED (PF11) is the heartbeat, driven in main.c. */

void ui_start(void);                    /* init GPIO and create the UI task */

void alert_raise(const char *reason);   /* start alert (no-op if already active) */
void alert_ack(void);                   /* acknowledge / silence */
int  alert_is_active(void);
const char *alert_reason(void);         /* text of the active alert, "" if none */

#endif
