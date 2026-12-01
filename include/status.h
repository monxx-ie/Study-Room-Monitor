#ifndef STATUS_H
#define STATUS_H

#include <stdint.h>

/* Latest sensor values, shared between tasks (sensor task writes,
 * display and later the connectivity task read). A copy is taken inside a
 * short critical section, so readers always get a consistent set. */
typedef struct {
    int      aht_ok;       /* last AHT10 read succeeded */
    int      als_ok;       /* last AP3216C read succeeded */
    int      imu_ok;       /* last ICM20608 read succeeded */
    int32_t  t100;         /* temperature, degC * 100 */
    int32_t  h100;         /* relative humidity, %RH * 100 */
    uint32_t lux100;       /* ambient light, lux * 100 */
    uint16_t ps;           /* proximity, 0..1023 */
    uint16_t ir;           /* IR level, 0..1023 */
    int      motion;       /* 1 = movement detected */
    uint32_t update_tick;  /* FreeRTOS tick of the last update, 0 = never */
    int16_t  acc_mg[3];    /* acceleration x,y,z in milli-g */
    int16_t  gyro_dps10[3];/* rotation x,y,z in 0.1 deg/s */
    uint32_t mag_mg;       /* acceleration magnitude in milli-g (about 1000 at rest) */
} status_t;

void status_set(const status_t *s);
void status_get(status_t *s);

#endif
