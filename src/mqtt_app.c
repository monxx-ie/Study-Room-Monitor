#include "mqtt_app.h"

#if defined(__has_include)
#if __has_include("secrets.h")
#include "secrets.h"      /* git-ignored: Wi-Fi, broker, topic group, command key */
#endif
#endif

#ifdef BROKER_HOST

#include "FreeRTOS.h"
#include "task.h"
#include "app_json.h"
#include "ctrl.h"
#include "log.h"
#include "mqtt_client.h"
#include "net.h"
#include "status.h"
#include <string.h>

#ifndef BROKER_PORT
#define BROKER_PORT 1883
#endif
#ifndef GROUP_ID
#define GROUP_ID "group1"
#endif
#ifndef DEVICE_ID
#define DEVICE_ID "studyroom1"
#endif
#ifndef BROKER_USER
#define BROKER_USER ""
#endif
#ifndef BROKER_PASS
#define BROKER_PASS ""
#endif
#ifdef CMD_KEY
#define CMD_KEY_STR CMD_KEY
#else
#define CMD_KEY_STR NULL
#endif

#define TOPIC_BASE   "bca182/" GROUP_ID
#define T_TELEMETRY  TOPIC_BASE "/telemetry"
#define T_STATUS     TOPIC_BASE "/status"
#define T_ACK        TOPIC_BASE "/ack"
#define T_CMD_IND    TOPIC_BASE "/cmd/indicator"
#define T_CMD_BUZ    TOPIC_BASE "/cmd/buzzer"

#define TELEMETRY_PERIOD_MS  5000u    /* inside the 5 to 10 s the project asks for */
#define STATUS_PERIOD_MS    30000u    /* plus an immediate message whenever the state changes */
#define KEEPALIVE_S            30u

void app_delay_ms(uint32_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static uint32_t uptime_s(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS / 1000u;
}

static void on_msg(const char *topic, const char *payload, size_t len)
{
    (void)len;
    cmd_kind_t kind = CMD_NONE;
    if (strcmp(topic, T_CMD_IND) == 0) {
        kind = CMD_INDICATOR;
    } else if (strcmp(topic, T_CMD_BUZ) == 0) {
        kind = CMD_BUZZER;
    } else {
        return;
    }
    char ack[256];
    int n = app_handle_command(kind, payload, CMD_KEY_STR, ack, sizeof(ack), uptime_s());
    if (n > 0) {
        mqtt_publish(T_ACK, ack, (size_t)n, 0);
        log_printf("MQTT cmd on %s -> %s\r\n", topic, ack);
    }
}

/* the part of the state that, when it changes, is worth an immediate status message */
static unsigned state_key(const status_t *st, const ctrl_state_t *c)
{
    return (unsigned)(c->led_mode | (c->led_on << 2) | (c->buzzer_on << 3) | ((c->alert[0] != '\0') << 4) |
                      (st->aht_ok << 5) | (st->als_ok << 6) | (st->imu_ok << 7));
}

static int publish_status(const status_t *st, const ctrl_state_t *c)
{
    char buf[320];
    int n = build_status(buf, sizeof(buf), DEVICE_ID, uptime_s(), st, c);
    return (n > 0) ? mqtt_publish(T_STATUS, buf, (size_t)n, 1) : -1;   /* retained */
}

void mqtt_app_run(void)
{
    uint32_t seq = 0;
    uint32_t fails = 0;
    TickType_t due = xTaskGetTickCount();
    char will[96];
    build_will(will, sizeof(will), DEVICE_ID);

    net_clear_events();
    log_printf("MQTT: broker %s:%d, topics %s/...\r\n", BROKER_HOST, BROKER_PORT, TOPIC_BASE);

    for (;;) {
        if (!net_is_up() || net_link_lost() || fails >= 20) {   /* 20 failed tries = about 1 minute */
            mqtt_close();
            net_recover();                         /* rejoin Wi-Fi, wait for DHCP */
            fails = 0;
            if (!net_is_up()) {
                vTaskDelay(pdMS_TO_TICKS(3000));
            }
            continue;
        }

        int rc = mqtt_open(BROKER_HOST, BROKER_PORT, DEVICE_ID, BROKER_USER, BROKER_PASS, T_STATUS, will,
                           (uint16_t)KEEPALIVE_S);
        if (rc != 0) {
            fails++;
            log_printf("MQTT: connect failed (%d), try %lu\r\n", rc, (unsigned long)fails);
            vTaskDelay(pdMS_TO_TICKS(3000));
            continue;
        }
        fails = 0;
        mqtt_subscribe(T_CMD_IND);
        mqtt_subscribe(T_CMD_BUZ);
        log_printf("MQTT: connected, subscribed to %s and %s\r\n", T_CMD_IND, T_CMD_BUZ);

        status_t st;
        ctrl_state_t cs;
        status_get(&st);
        ctrl_get_state(&cs);
        publish_status(&st, &cs);
        unsigned last_key = state_key(&st, &cs);
        TickType_t last_status = xTaskGetTickCount();

        for (;;) {
            if (net_link_lost() || mqtt_poll(100, on_msg) < 0 || mqtt_keepalive() < 0) {
                log_printf("MQTT: connection lost\r\n");
                break;
            }
            TickType_t now = xTaskGetTickCount();

            /* telemetry on a fixed schedule; seq counts every period, so a gap in seq = samples lost */
            uint32_t late = (uint32_t)(now - due);
            if ((int32_t)late >= (int32_t)TELEMETRY_PERIOD_MS) {
                uint32_t skip = late / TELEMETRY_PERIOD_MS;
                seq += skip;
                due += skip * TELEMETRY_PERIOD_MS;
            }
            if ((int32_t)(now - due) >= 0) {
                status_get(&st);
                if (st.update_tick != 0) {         /* wait for the first sensor update */
                    char buf[448];
                    int n = build_telemetry(buf, sizeof(buf), DEVICE_ID, seq, uptime_s(), &st);
                    if (n <= 0 || mqtt_publish(T_TELEMETRY, buf, (size_t)n, 0) != 0) {
                        log_printf("MQTT: telemetry publish failed\r\n");
                        break;
                    }
                    seq++;
                    if ((seq % 12u) == 1u) {
                        log_printf("MQTT: telemetry seq %lu sent, stack min %u\r\n", (unsigned long)(seq - 1),
                                   (unsigned)uxTaskGetStackHighWaterMark(NULL));
                    }
                }
                due += TELEMETRY_PERIOD_MS;
            }

            status_get(&st);
            ctrl_get_state(&cs);
            unsigned key = state_key(&st, &cs);
            uint32_t since = (uint32_t)(now - last_status);
            /* a changed state is sent at once, but at most once per second: the LED and buzzer
             * blink during an alert and would otherwise flood the broker */
            if ((key != last_key && since >= 1000u) || since >= STATUS_PERIOD_MS) {
                if (publish_status(&st, &cs) != 0) {
                    break;
                }
                last_key = key;
                last_status = now;
            }
        }
        mqtt_close();
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

#endif /* BROKER_HOST */
