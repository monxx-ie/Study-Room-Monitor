#ifndef MQTT_CLIENT_H
#define MQTT_CLIENT_H

#include <stddef.h>
#include <stdint.h>

/* Minimal MQTT 3.1.1 client over lwIP sockets (QoS 0 only, one connection,
 * no TLS). Call everything from ONE task (the net task): the buffers are
 * shared. It never blocks longer than the timeouts below, so the Wi-Fi
 * recovery in the caller can always run. */

/* Called for every PUBLISH received. topic and payload are NUL-terminated and
 * valid only during the call. */
typedef void (*mqtt_msg_cb)(const char *topic, const char *payload, size_t len);

/* Connects and waits for CONNACK. Returns 0 or a negative error:
 * -1 DNS, -2 socket, -3 connect (5 s limit), -4 send / packet too big,
 * -5 no CONNACK, -6 broker refused (wrong user/password, ...).
 * will_topic may be NULL. user/pass may be NULL or "". */
int mqtt_open(const char *host, int port, const char *client_id, const char *user, const char *pass,
              const char *will_topic, const char *will_msg, uint16_t keepalive_s);

int mqtt_subscribe(const char *topic);                                   /* 0 ok, -1 error */
int mqtt_publish(const char *topic, const char *payload, size_t len, int retain);   /* 0 ok, -1 error */

/* Waits up to wait_ms for one incoming packet and handles it. Returns 0 (also
 * when nothing arrived) or -1 when the connection is lost. */
int mqtt_poll(uint32_t wait_ms, mqtt_msg_cb cb);

/* Sends PINGREQ when the link has been quiet, and returns -1 when the broker
 * has been silent for 1.5 x keepalive. Call about every 100 ms. */
int mqtt_keepalive(void);

void mqtt_close(void);

#endif
