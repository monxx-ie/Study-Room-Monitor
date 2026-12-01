/* PC stand-in for the board: runs the REAL mqtt_client.c and app_json.c
 * (built with -DHOST_TEST) against a broker, with fake outputs and fake sensor
 * values. Not part of the firmware build.
 *
 * usage: host_device HOST PORT USER PASS SECONDS */
#include "app_json.h"
#include "ctrl.h"
#include "mqtt_client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define BASE "bca182/group1"
#define KEY  "test-key"

/* ---- fake outputs ---- */
static int g_mode, g_led, g_buz, g_lock;
void ctrl_set_led_mode(int m) { g_mode = m; g_led = (m == CTRL_LED_ON); }
void ctrl_buzzer_pulse(uint32_t ms) { (void)ms; g_buz = 1; }
void ctrl_buzzer_off(void) { g_buz = 0; }
int ctrl_local_lock_active(void) { return g_lock; }
void ctrl_get_state(ctrl_state_t *s)
{
    s->led_mode = g_mode;
    s->led_on = g_led;
    s->buzzer_on = g_buz;
    strcpy(s->alert, "");
}
void app_delay_ms(uint32_t ms) { usleep(ms * 1000u); }

static void on_msg(const char *topic, const char *payload, size_t len)
{
    (void)len;
    cmd_kind_t kind = CMD_NONE;
    if (strcmp(topic, BASE "/cmd/indicator") == 0) {
        kind = CMD_INDICATOR;
    } else if (strcmp(topic, BASE "/cmd/buzzer") == 0) {
        kind = CMD_BUZZER;
    } else if (strcmp(topic, BASE "/test/lock") == 0) {
        g_lock = (payload[0] == '1');            /* test hook: pretend a button was just pressed */
        return;
    } else {
        return;
    }
    char ack[256];
    int n = app_handle_command(kind, payload, KEY, ack, sizeof(ack), 42);
    if (n > 0) {
        mqtt_publish(BASE "/ack", ack, (size_t)n, 0);
    }
}

static uint32_t ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000u + t.tv_nsec / 1000000u);
}

int main(int argc, char **argv)
{
    if (argc < 6) {
        return 2;
    }
    char will[96];
    build_will(will, sizeof(will), "studyroom1");
    int rc = mqtt_open(argv[1], atoi(argv[2]), "studyroom1", argv[3], argv[4], BASE "/status", will, 30);
    if (rc != 0) {
        printf("open failed %d\n", rc);
        return 10 + (-rc);
    }
    mqtt_subscribe(BASE "/cmd/indicator");
    mqtt_subscribe(BASE "/cmd/buzzer");
    mqtt_subscribe(BASE "/test/lock");

    status_t st;
    memset(&st, 0, sizeof(st));
    st.aht_ok = st.als_ok = st.imu_ok = 1;
    st.t100 = -105;                  /* -1.05 C: tests the sign handling */
    st.h100 = 6120;
    st.lux100 = 12345;
    st.ps = 12;
    st.ir = 3;
    st.motion = 1;
    st.acc_mg[0] = -12; st.acc_mg[1] = 30; st.acc_mg[2] = 998;
    st.gyro_dps10[0] = -15; st.gyro_dps10[1] = 7; st.gyro_dps10[2] = 0;
    st.mag_mg = 999;
    st.update_tick = 1;

    ctrl_state_t cs;
    char buf[448];
    ctrl_get_state(&cs);
    int n = build_status(buf, sizeof(buf), "studyroom1", 0, &st, &cs);
    mqtt_publish(BASE "/status", buf, (size_t)n, 1);

    uint32_t seq = 0, start = ms(), last = ms() - 1000, run = (uint32_t)atoi(argv[5]) * 1000u;
    while (ms() - start < run) {
        if (mqtt_poll(50, on_msg) < 0 || mqtt_keepalive() < 0) {
            printf("connection lost\n");
            return 3;
        }
        if (ms() - last >= 1000) {
            last = ms();
            if (seq == 3) {
                st.aht_ok = 0;           /* one failed sensor read: the message must carry no fake values */
            } else {
                st.aht_ok = 1;
            }
            n = build_telemetry(buf, sizeof(buf), "studyroom1", seq, (ms() - start) / 1000u, &st);
            if (n <= 0 || mqtt_publish(BASE "/telemetry", buf, (size_t)n, 0) != 0) {
                printf("publish failed\n");
                return 4;
            }
            seq++;
        }
    }
    mqtt_close();
    printf("done\n");
    return 0;
}
