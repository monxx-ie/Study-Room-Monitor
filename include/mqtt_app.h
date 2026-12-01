#ifndef MQTT_APP_H
#define MQTT_APP_H

/* The communication task's main loop (called from net.c once Wi-Fi and DHCP
 * are up): keeps the MQTT connection, publishes telemetry and status, receives
 * commands and answers each with an acknowledgment. Never returns.
 * Only built when BROKER_HOST is defined in include/secrets.h. */
void mqtt_app_run(void);

#endif
