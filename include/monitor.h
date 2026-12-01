#ifndef MONITOR_H
#define MONITOR_H

#include <stdint.h>
#include "status.h"

/* Local alert rules. Pure logic: no hardware or FreeRTOS calls, so it can be
 * unit tested on a PC.
 *
 * Rules (documented thresholds, to be justified in the report):
 *  - A condition must be true for MON_CONFIRM readings in a row before it
 *    raises an alert (sensor update every 2 s -> about 4 s).
 *  - Hysteresis stops a value sitting on a threshold from flapping.
 *  - After the caregiver acknowledges, the same condition stays silent for
 *    MON_MUTE_MS, then reminds again if it is still true.
 *  - A sensor that fails MON_FAULT_AFTER reads in a row is a device fault.
 *    A missing sensor is never treated as "room is fine".
 *  - Proximity is only a local obstruction/placement indication. */

#define MON_TEMP_MAX_C100   3200   /* 32.00 C  study room too warm (tune on site) */
#define MON_TEMP_MIN_C100   1500   /* 15.00 C */
#define MON_HUM_MAX_H100    10001   /* 85.00 %RH (tune on site) */
#define MON_HUM_MIN_H100    2500   /* 25.00 %RH */
/* Obstruction (proximity). Earlier this was disabled because the sensor was
 * read with a 6-byte burst that returned wrong data; reading the registers one
 * at a time (see ap3216c.c) fixed it: a hand or paper over the sensor gives
 * about 1023. Rule: proximity more than MON_PS_DELTA above its normal level
 * while the room light is not rising. Proximity is a placement indication
 * only, not infant presence. */
#ifndef MON_OBSTRUCT_ENABLED
#define MON_OBSTRUCT_ENABLED   1
#endif
#define MON_PS_DELTA          10
#define MON_LUX_RISE_SLACK   500   /* 5.00 lux, in lux*100, allowed light rise */

#define MON_HYST_T100        100   /* 1.00 C */
#define MON_HYST_H100        300   /* 3.00 %RH */
#define MON_HYST_PS            3
#define MON_PS_BASE_SHIFT      3   /* baseline moves 1/8 of the gap per reading */

#define MON_CONFIRM            2   /* consecutive readings */
#define MON_FAULT_AFTER        3   /* consecutive failed reads */
#define MON_MUTE_MS        60000u  /* silence after acknowledge */

typedef enum {
    MON_FAULT = 0,
    MON_TEMP_HIGH,
    MON_TEMP_LOW,
    MON_HUM_HIGH,
    MON_HUM_LOW,
    MON_OBSTRUCT,
    MON_COUNT
} mon_cond_t;

typedef struct {
    uint8_t  on[MON_COUNT];          /* condition currently true (with hysteresis) */
    uint8_t  count[MON_COUNT];       /* consecutive readings it was true */
    uint32_t mute_until[MON_COUNT];  /* ms tick until which it stays silent */
    uint8_t  fail[3];                /* consecutive failed reads: aht, als, imu */
    int32_t  ps_base;                /* slowly tracked normal proximity level */
    int32_t  lux_base;               /* slowly tracked normal light level, lux*100 */
    uint8_t  ps_base_valid;
    int      prev_alert;             /* alert state at the last evaluation */
} monitor_t;

void        monitor_init(monitor_t *m);

/* Call once per sensor update. now_ms is a free-running millisecond tick.
 * Returns the condition to raise now, or -1 for none. */
int         monitor_eval(monitor_t *m, const status_t *s, uint32_t now_ms, int alert_active);

const char *monitor_name(int cond);  /* short text, max 12 characters */

#endif
