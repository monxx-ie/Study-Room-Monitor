#ifndef NET_H
#define NET_H

#include <stdint.h>

/* Wi-Fi + IP connection manager (RW007 + lwIP). */

/* Creates the network task: joins the Wi-Fi from secrets.h, starts lwIP and
 * DHCP. Call after the scheduler objects exist, before vTaskStartScheduler. */
void net_start(void);

/* 1 when the board has an IP address from DHCP. */
int net_is_up(void);

/* Used by the MQTT loop (mqtt_app.c). */
int  net_link_lost(void);      /* 1 when the Wi-Fi module reported a disconnect */
void net_clear_events(void);   /* forget connect/disconnect events seen so far */
void net_recover(void);        /* leave the link down, rejoin Wi-Fi, wait for DHCP */

#endif
