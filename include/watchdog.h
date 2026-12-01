#ifndef WATCHDOG_H
#define WATCHDOG_H

/* Hardware watchdog (IWDG, 8 s timeout) with a supervisor task.
 *
 * Every important task calls wdg_checkin() with its own bit once per loop.
 * The supervisor checks every 3 s. It only feeds the hardware watchdog if
 * ALL tasks checked in; if one is stuck, it logs which one and stops
 * feeding, and the board resets by itself after at most 8 s.
 * (Stack overflow and malloc failure hooks also end up here: they spin, so
 * the watchdog resets the board.) */

#define WDG_SENSOR  (1u << 0)
#define WDG_UI      (1u << 1)
#define WDG_LCD     (1u << 2)
#define WDG_LOG     (1u << 3)
#define WDG_ALL     (WDG_SENSOR | WDG_UI | WDG_LCD | WDG_LOG)

void wdg_report_reset_cause(void);   /* call once at boot, before wdg_start */
void wdg_start(void);                /* starts IWDG and the supervisor task */
void wdg_checkin(unsigned bit);

/* Test hook: the sensor task spins forever once requested, so you can see
 * the watchdog catch a stuck task (LEFT button). */
void wdg_test_request_hang(void);
int  wdg_test_hang_requested(void);

#endif
