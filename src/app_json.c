#include "app_json.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

/* ---------- tiny JSON reader (flat objects, string / bare values) ---------- */

static int safe_char(char c)
{
    /* printable ASCII, no quote or backslash: nothing that could break out of
     * a JSON string when the value is echoed back in an acknowledgment */
    return c >= 0x20 && c <= 0x7E && c != '"' && c != '\\';
}

int json_get_str(const char *js, const char *key, char *out, size_t n)
{
    if (js == NULL || key == NULL || out == NULL || n < 2) {
        return -1;
    }
    char pat[40];
    int pl = snprintf(pat, sizeof(pat), "\"%s\"", key);
    if (pl <= 0 || pl >= (int)sizeof(pat)) {
        return -1;
    }
    const char *s = js;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') {
        s++;
    }
    if (*s != '{') {
        return -1;                                  /* not a JSON object */
    }
    const char *p = s;
    while ((p = strstr(p, pat)) != NULL) {
        const char *q = p + pl;
        while (*q == ' ' || *q == '\t') {
            q++;
        }
        if (*q != ':') {                            /* the name appeared as a value, keep looking */
            p += pl;
            continue;
        }
        q++;
        while (*q == ' ' || *q == '\t') {
            q++;
        }
        size_t i = 0;
        if (*q == '"') {
            q++;
            while (*q != '"') {
                if (*q == '\0' || !safe_char(*q) || i >= n - 1) {
                    return -1;
                }
                out[i++] = *q++;
            }
        } else {                                    /* bare token: number, true, false */
            while (*q != '\0' && *q != ',' && *q != '}' && *q != ' ' && *q != '\r' && *q != '\n' &&
                   *q != '\t') {
                if (!safe_char(*q) || i >= n - 1) {
                    return -1;
                }
                out[i++] = *q++;
            }
        }
        out[i] = '\0';
        return i > 0 ? 0 : -1;
    }
    return -1;
}

static void upper(char *s)
{
    for (; *s; s++) {
        if (*s >= 'a' && *s <= 'z') {
            *s = (char)(*s - 'a' + 'A');
        }
    }
}

const char *cmd_parse(cmd_kind_t kind, const char *payload, const char *key_required, cmd_t *out)
{
    memset(out, 0, sizeof(*out));
    out->kind = kind;
    if (payload == NULL || json_get_str(payload, "command_id", out->id, sizeof(out->id)) != 0) {
        out->id[0] = '\0';
        return "malformed";
    }
    if (key_required != NULL && key_required[0] != '\0') {
        char k[48];
        if (json_get_str(payload, "key", k, sizeof(k)) != 0 || strcmp(k, key_required) != 0) {
            return "unauthorized";
        }
    }
    char val[16];
    if (json_get_str(payload, kind == CMD_INDICATOR ? "mode" : "state", val, sizeof(val)) != 0) {
        return "malformed";
    }
    upper(val);
    if (kind == CMD_INDICATOR) {
        if (strcmp(val, "AUTO") == 0) {
            out->value = CTRL_LED_AUTO;
        } else if (strcmp(val, "ON") == 0) {
            out->value = CTRL_LED_ON;
        } else if (strcmp(val, "OFF") == 0) {
            out->value = CTRL_LED_OFF;
        } else {
            return "bad_value";
        }
    } else if (kind == CMD_BUZZER) {
        if (strcmp(val, "ON") == 0) {
            out->value = 1;
        } else if (strcmp(val, "OFF") == 0) {
            out->value = 0;
        } else {
            return "bad_value";
        }
    } else {
        return "malformed";
    }
    return NULL;
}

/* ---------- JSON builders ---------- */

typedef struct {
    char  *p;
    size_t n;
    size_t off;
    int    err;
} jb_t;

static void jb_add(jb_t *b, const char *fmt, ...)
{
    if (b->err) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(b->p + b->off, b->n - b->off, fmt, ap);
    va_end(ap);
    if (r < 0 || (size_t)r >= b->n - b->off) {
        b->err = 1;
        return;
    }
    b->off += (size_t)r;
}

static int jb_done(const jb_t *b)
{
    return b->err ? -1 : (int)b->off;
}

/* value*100 -> "-12.34", value*10 -> "-1.2" (no float printf needed) */
static void fmt100(char *o, size_t n, int32_t v)
{
    uint32_t a = v < 0 ? (uint32_t)(-v) : (uint32_t)v;
    snprintf(o, n, "%s%lu.%02lu", v < 0 ? "-" : "", (unsigned long)(a / 100), (unsigned long)(a % 100));
}

static void fmt10(char *o, size_t n, int32_t v)
{
    uint32_t a = v < 0 ? (uint32_t)(-v) : (uint32_t)v;
    snprintf(o, n, "%s%lu.%lu", v < 0 ? "-" : "", (unsigned long)(a / 10), (unsigned long)(a % 10));
}

static const char *tf(int v)
{
    return v ? "true" : "false";
}

const char *led_mode_name(int mode)
{
    return mode == CTRL_LED_ON ? "ON" : (mode == CTRL_LED_OFF ? "OFF" : "AUTO");
}

int build_telemetry(char *out, size_t n, const char *device_id, uint32_t seq, uint32_t uptime_s,
                    const status_t *st)
{
    jb_t b = { out, n, 0, 0 };
    char a[16], c[16], d[16];
    jb_add(&b, "{\"device_id\":\"%s\",\"seq\":%lu,\"uptime_s\":%lu", device_id, (unsigned long)seq,
           (unsigned long)uptime_s);
    if (st->aht_ok) {
        fmt100(a, sizeof(a), st->t100);
        fmt100(c, sizeof(c), st->h100);
        jb_add(&b, ",\"temperature_c\":%s,\"humidity_pct\":%s", a, c);
    }
    if (st->als_ok) {
        fmt100(a, sizeof(a), (int32_t)st->lux100);
        jb_add(&b, ",\"light_lux\":%s,\"proximity\":%u,\"ir\":%u", a, (unsigned)st->ps, (unsigned)st->ir);
    }
    if (st->imu_ok) {
        fmt10(a, sizeof(a), st->gyro_dps10[0]);
        fmt10(c, sizeof(c), st->gyro_dps10[1]);
        fmt10(d, sizeof(d), st->gyro_dps10[2]);
        jb_add(&b,
               ",\"accel_x_mg\":%d,\"accel_y_mg\":%d,\"accel_z_mg\":%d,\"accel_mag_mg\":%lu"
               ",\"gyro_x_dps\":%s,\"gyro_y_dps\":%s,\"gyro_z_dps\":%s,\"motion\":%s",
               (int)st->acc_mg[0], (int)st->acc_mg[1], (int)st->acc_mg[2], (unsigned long)st->mag_mg, a, c, d,
               tf(st->motion));
    }
    jb_add(&b, ",\"aht10_ok\":%s,\"ap3216c_ok\":%s,\"icm20608_ok\":%s}", tf(st->aht_ok), tf(st->als_ok),
           tf(st->imu_ok));
    return jb_done(&b);
}

int build_status(char *out, size_t n, const char *device_id, uint32_t uptime_s, const status_t *st,
                 const ctrl_state_t *c)
{
    jb_t b = { out, n, 0, 0 };
    jb_add(&b,
           "{\"device_id\":\"%s\",\"online\":true,\"uptime_s\":%lu,\"led_mode\":\"%s\",\"led\":\"%s\","
           "\"buzzer\":\"%s\",\"alert\":\"%s\",\"aht10_ok\":%s,\"ap3216c_ok\":%s,\"icm20608_ok\":%s}",
           device_id, (unsigned long)uptime_s, led_mode_name(c->led_mode), c->led_on ? "ON" : "OFF",
           c->buzzer_on ? "ON" : "OFF", c->alert, tf(st->aht_ok), tf(st->als_ok), tf(st->imu_ok));
    return jb_done(&b);
}

int build_will(char *out, size_t n, const char *device_id)
{
    jb_t b = { out, n, 0, 0 };
    jb_add(&b, "{\"device_id\":\"%s\",\"online\":false}", device_id);
    return jb_done(&b);
}

int build_ack(char *out, size_t n, const char *cmd_id, const char *reason, uint32_t uptime_s,
              const ctrl_state_t *c)
{
    jb_t b = { out, n, 0, 0 };
    jb_add(&b,
           "{\"command_id\":\"%s\",\"result\":\"%s\",\"reason\":\"%s\",\"led_mode\":\"%s\",\"led\":\"%s\","
           "\"buzzer\":\"%s\",\"alert\":\"%s\",\"uptime_s\":%lu}",
           cmd_id, reason ? "rejected" : "accepted", reason ? reason : "", led_mode_name(c->led_mode),
           c->led_on ? "ON" : "OFF", c->buzzer_on ? "ON" : "OFF", c->alert, (unsigned long)uptime_s);
    return jb_done(&b);
}

/* ---------- command execution ---------- */

int app_handle_command(cmd_kind_t kind, const char *payload, const char *key_required, char *ack,
                       size_t ack_n, uint32_t uptime_s)
{
    cmd_t c;
    const char *why = cmd_parse(kind, payload, key_required, &c);
    if (why == NULL && ctrl_local_lock_active()) {
        why = "local_lock";                       /* a button was pressed a moment ago: local wins */
    }
    if (why == NULL) {
        if (kind == CMD_INDICATOR) {
            ctrl_set_led_mode(c.value);
        } else if (c.value) {
            ctrl_buzzer_pulse(5000);              /* ON sounds for 5 s, then stops by itself */
        } else {
            ctrl_buzzer_off();
        }
        app_delay_ms(80);                         /* let the output task apply it, then read the pins */
    }
    ctrl_state_t cs;
    ctrl_get_state(&cs);
    return build_ack(ack, ack_n, c.id, why, uptime_s, &cs);
}
